#include "core.h"

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <strsafe.h>

namespace Aoi
{
    void Panic(LogFile* logFile, const char16* fmt, ...)
    {
        char16 msgBuf[512];
        va_list args;
        va_start(args, fmt);
        ::StringCchVPrintfW(msgBuf, _countof(msgBuf), fmt, args);
        va_end(args);

        if (logFile != nullptr)
            Aoi::LogError(*logFile, L"%ls", msgBuf);

        char16 finalBuffer[1024];
        ::StringCchPrintfW(finalBuffer, _countof(finalBuffer),
            L"Critical error!\n\n"
            L"Message: %ls\n"
            L"Application will be closed!",
            msgBuf);

        ::MessageBoxW(NULL, finalBuffer, L"Aoi - Critical Error", 
            MB_OK | MB_ICONERROR | MB_SETFOREGROUND | MB_SYSTEMMODAL);

        if (::IsDebuggerPresent())
            __debugbreak();

        ::ExitProcess(1);
    }

    struct AllocHeader
    {
        void*  RawPtr;
        size_t Size;
        size_t Magic;
    };

    Allocator g_GlobalAlloc{ "Global" };

    void* Alloc(Allocator& alloc, size_t size, size_t alignment)
    {
        if (alignment < alignof(std::max_align_t))
            alignment = alignof(std::max_align_t);
        alignment = std::bit_ceil(alignment);

        const size_t overhead = sizeof(AllocHeader) + alignment - 1;
        if (overhead < sizeof(AllocHeader) || size > kSizeMax - overhead)
            return nullptr;

        void* raw = malloc(size + overhead);
        if (!raw) return nullptr;

        const size_t current = alloc.TotalAllocated.fetch_add(size, std::memory_order_relaxed) + size;
        size_t prevMax = alloc.MaxAllocated.load(std::memory_order_relaxed);
        while (current > prevMax && !alloc.MaxAllocated.compare_exchange_weak(prevMax, current, std::memory_order_relaxed)) {}

        const uintptr_t alignedAddr = (reinterpret_cast<uintptr_t>(raw) + sizeof(AllocHeader) + alignment - 1) & ~(alignment - 1);
        AllocHeader* header = reinterpret_cast<AllocHeader*>(alignedAddr - sizeof(AllocHeader));
        header->RawPtr = raw;
        header->Size = size;
        header->Magic = (size_t)&alloc;

        return reinterpret_cast<void*>(alignedAddr);
    }

    void Free(Allocator& alloc, void* ptr)
    {
        if (!ptr) return;

        AllocHeader* header = reinterpret_cast<AllocHeader*>(reinterpret_cast<uint8*>(ptr) - sizeof(AllocHeader));
        AOI_ASSERT(header->Magic == (size_t)&alloc);

        void* raw = header->RawPtr;
        header->Magic = 0;
        alloc.TotalAllocated.fetch_sub(header->Size, std::memory_order_relaxed);

        free(raw);
    }

    struct IniFileEntry
    {
        const char*         Name;
        size_t              Hash;
        void*               Data;
        IniFileWrite        WriteFn;
        IniFileRead         ReadFn;
    };

    struct IniFileSection
    {
        const char*         Name;
        size_t              Hash;
        Vector<IniFileEntry> Entries;
    };

    IniFile::~IniFile()
    {
        for (IniFileSection* section : Sections) 
            Delete(section);
    }

    void IniSave(IniFile& iniFile)
    {
        if (iniFile.FileName == nullptr || iniFile.FileName[0] == L'\0')
            return;

        HANDLE hFile = ::CreateFileW(iniFile.FileName, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hFile == INVALID_HANDLE_VALUE)
            return;

        StringBuilder<512> lineSb;
        IniStringBuilder valSb;
        DWORD written = 0;

        for (const IniFileSection* section : iniFile.Sections)
        {
            if (section->Entries.Empty())
                continue;

            lineSb.Clear();
            lineSb.AppendF("[%s]", section->Name);
            ::WriteFile(hFile, lineSb.CStr(), static_cast<DWORD>(lineSb.SizeInBytes()), &written, nullptr);
            ::WriteFile(hFile, "\r\n", 2, &written, nullptr);

            for (const IniFileEntry& entry : section->Entries)
            {
                if (!entry.WriteFn)
                    continue;
                valSb.Clear();
                entry.WriteFn(entry.Data, valSb);

                lineSb.Clear();
                lineSb.AppendF("%s=%s", entry.Name, valSb.CStr());
                ::WriteFile(hFile, lineSb.CStr(), static_cast<DWORD>(lineSb.SizeInBytes()), &written, nullptr);
                ::WriteFile(hFile, "\r\n", 2, &written, nullptr);
            }
        }

        ::CloseHandle(hFile);
    }

    void IniLoad(IniFile& iniFile)
    {
        HANDLE hFile = ::CreateFileW(iniFile.FileName, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hFile == INVALID_HANDLE_VALUE) 
            return;

        DWORD size = ::GetFileSize(hFile, nullptr);
        if (size == 0 || size == INVALID_FILE_SIZE)
        { 
            ::CloseHandle(hFile); 
            return; 
        }

        Vector<char> buffer; 
        buffer.Resize((size_t)size + 1);
        DWORD read = 0;
        const BOOL ok = ::ReadFile(hFile, buffer.Data(), size, &read, NULL);
        ::CloseHandle(hFile);
        if (!ok || read == 0)
            return;
        buffer[read] = '\0';

        const char* fileEnd = &buffer[read];
        char* line = buffer.begin();
        if (read >= 3 &&
            static_cast<uint8>(line[0]) == 0xEF &&
            static_cast<uint8>(line[1]) == 0xBB &&
            static_cast<uint8>(line[2]) == 0xBF)
        {
            line += 3;
        }

        IniFileSection* activeSection = nullptr;
        while (line < fileEnd)
        {
            char* lineEnd = line;
            while (lineEnd < fileEnd && *lineEnd != '\n' && *lineEnd != '\r')
                ++lineEnd;
            *lineEnd = '\0';

            char* trimmedStart = line;
            while (trimmedStart < lineEnd && (*trimmedStart == ' ' || *trimmedStart == '\t'))
                ++trimmedStart;
            char* trimmedEnd = lineEnd;
            while (trimmedEnd > trimmedStart && (*(trimmedEnd - 1) == ' ' || *(trimmedEnd - 1) == '\t'))
                --trimmedEnd;
            *trimmedEnd = '\0';

            if (trimmedStart < trimmedEnd && *trimmedStart != ';' && *trimmedStart != '#')
            {
                if (*trimmedStart == '[' && *(trimmedEnd - 1) == ']')
                {
                    activeSection = nullptr;
                    size_t hash = Hash(trimmedStart + 1, (size_t)(trimmedEnd - trimmedStart - 2));
                    for (IniFileSection* section : iniFile.Sections)
                    {
                        if (section->Hash == hash)
                        {
                            activeSection = section;
                            break;
                        }
                    }
                }
                else if (activeSection != nullptr)
                {
                    char* sep = strchr(trimmedStart, '=');
                    if (sep != nullptr)
                    {
                        char* keyEnd = sep;
                        while (keyEnd > trimmedStart && (*(keyEnd - 1) == ' ' || *(keyEnd - 1) == '\t'))
                            --keyEnd;
                        *keyEnd = '\0';

                        char* valStart = sep + 1;
                        while (*valStart == ' ' || *valStart == '\t')
                            ++valStart;

                        size_t hash = Hash(trimmedStart, (size_t)(keyEnd - trimmedStart));
                        for (IniFileEntry& entry : activeSection->Entries)
                        {
                            if (entry.Hash == hash && entry.ReadFn)
                            {
                                entry.ReadFn(entry.Data, valStart);
                                break;
                            }
                        }
                    }
                }
            }

            line = lineEnd + 1;
            while (line < fileEnd && (*line == '\n' || *line == '\r'))
                ++line;
        }
    }

    void IniAddEntry(IniFile& iniFile, const char* section, const char* name, void* data, IniFileWrite writeFn, IniFileRead readFn)
    {
        size_t sectionHash = Hash(section);

        IniFileEntry newEntry{name, Hash(name), data, writeFn, readFn};

        for (IniFileSection* section : iniFile.Sections)
        {
            if (section->Hash == sectionHash)
            {
                for (const IniFileEntry& entry : section->Entries)
                {
                    if (entry.Hash == newEntry.Hash)
                        return;
                }

                section->Entries.PushBack(newEntry);
                return;
            }
        }

        IniFileSection* newSection = New<IniFileSection>();
        newSection->Name = section;
        newSection->Hash = sectionHash;
        newSection->Entries.PushBack(newEntry);

        iniFile.Sections.PushBack(newSection);
    }

    void IniRemoveEntry(IniFile& iniFile, const char* section, const char* name)
    {
        size_t nameHash = Hash(name);
        size_t sectionHash = Hash(section);

        for (IniFileSection* section : iniFile.Sections)
        {
            if (section->Hash != sectionHash)
                continue;

            auto& entries = section->Entries;
            for (size_t i = 0; i < entries.Size(); ++i)
            {
                IniFileEntry& entry = entries[i];
                if (entry.Hash == nameHash)
                {
                    entries.Erase(i);
                    return;
                }
            }
        }
    }

    static_assert(sizeof(SRWLOCK) == sizeof(void*) && alignof(SRWLOCK) == alignof(void*));

    static PSRWLOCK GetLogLock(LogFile& logFile)
    {
        return reinterpret_cast<PSRWLOCK>(&logFile.Lock);
    }

    static void OpenLogConsoleLocked(LogFile& logFile)
    {
        if (logFile.hConsole != 0)
            return;

        if (::GetConsoleWindow() == nullptr)
            logFile.OwnsConsole = ::AllocConsole() == TRUE;

        if (logFile.OwnsConsole)
        {
            if (HWND hConsoleWnd = ::GetConsoleWindow())
            {
                if (HMENU hMenu = ::GetSystemMenu(hConsoleWnd, FALSE))
                    ::DeleteMenu(hMenu, SC_CLOSE, MF_BYCOMMAND);
            }

            FILE* tmp = nullptr;
            freopen_s(&tmp, "CONOUT$", "w", stdout);
            freopen_s(&tmp, "CONOUT$", "w", stderr);
            freopen_s(&tmp, "CONIN$", "r", stdin);

            ::SetConsoleTitleW(L"Aoi Log Console");
        }

        HANDLE hConsole = ::GetStdHandle(STD_OUTPUT_HANDLE);
        DWORD mode = 0;
        if (hConsole == nullptr || hConsole == INVALID_HANDLE_VALUE || !::GetConsoleMode(hConsole, &mode))
        {
            HANDLE hConOut = ::CreateFileW(
                L"CONOUT$",
                GENERIC_READ | GENERIC_WRITE,
                FILE_SHARE_READ | FILE_SHARE_WRITE,
                nullptr,
                OPEN_EXISTING,
                0,
                nullptr);
            if (hConOut != INVALID_HANDLE_VALUE)
            {
                logFile.hConsole = (Handle)hConOut;
                logFile.OwnsConsoleHandle = true;
            }
        }
        else
        {
            logFile.hConsole = (Handle)hConsole;
            logFile.OwnsConsoleHandle = false;
        }
    }

    void InitLogFile(LogFile& logFile, const char16* fileName, bool useConsole)
    {
        ::AcquireSRWLockExclusive(GetLogLock(logFile));

        if (logFile.hFile != 0 && (HANDLE)logFile.hFile != INVALID_HANDLE_VALUE)
        {
            ::FlushFileBuffers((HANDLE)logFile.hFile);
            ::CloseHandle((HANDLE)logFile.hFile);
            logFile.hFile = 0;
        }

        wchar_t prevName[MAX_PATH];
        const Aoi::char16* baseName = fileName;
        for (const Aoi::char16* p = fileName; *p != L'\0'; ++p)
        {
            if (*p == L'\\' || *p == L'/')
                baseName = p + 1;
        }
        const int dirLen = (int)(baseName - fileName);
        if (SUCCEEDED(::StringCchPrintfW(prevName, MAX_PATH, L"%.*s" L"prev_%ls", dirLen, fileName, baseName)))
        {
            ::DeleteFileW(prevName);
            ::MoveFileExW(fileName, prevName, MOVEFILE_REPLACE_EXISTING);
        }

        HANDLE hFile = ::CreateFileW(fileName, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hFile != INVALID_HANDLE_VALUE) 
        {
            logFile.hFile = (Handle)hFile;
            uint16 bom = 0xFEFF;
            DWORD written;
            ::WriteFile(hFile, &bom, sizeof(bom), &written, NULL);
        }

        if (useConsole)
            OpenLogConsoleLocked(logFile);

        ::ReleaseSRWLockExclusive(GetLogLock(logFile));
    }

    static void CloseOwnedConsoleLocked(LogFile& logFile)
    {
        if (logFile.OwnsConsoleHandle && logFile.hConsole != 0)
            ::CloseHandle((HANDLE)logFile.hConsole);
        logFile.OwnsConsoleHandle = false;
        logFile.hConsole = 0;
        if (logFile.OwnsConsole)
        {
            logFile.OwnsConsole = false;
            FILE* tmp = nullptr;
            freopen_s(&tmp, "NUL", "w", stdout);
            freopen_s(&tmp, "NUL", "w", stderr);
            freopen_s(&tmp, "NUL", "r", stdin);
            ::FreeConsole();
        }
    }

    void SetLogConsoleEnabled(LogFile& logFile, bool enabled)
    {
        ::AcquireSRWLockExclusive(GetLogLock(logFile));
        if (enabled)
            OpenLogConsoleLocked(logFile);
        else if (logFile.hConsole != 0 || logFile.OwnsConsole)
            CloseOwnedConsoleLocked(logFile);
        ::ReleaseSRWLockExclusive(GetLogLock(logFile));
    }

    void CloseLogFile(LogFile& logFile)
    {
        ::AcquireSRWLockExclusive(GetLogLock(logFile));

        HANDLE hFile = (HANDLE)logFile.hFile;
        if (hFile != nullptr && hFile != INVALID_HANDLE_VALUE)
        {
            ::FlushFileBuffers(hFile);
            ::CloseHandle(hFile);
            logFile.hFile = 0;
        }

        CloseOwnedConsoleLocked(logFile);

        ::ReleaseSRWLockExclusive(GetLogLock(logFile));
    }

    static void LogV(LogFile& logFile, const char16* tag, WORD textCol, bool flushFile, const char16* fmt, va_list args)
    {
        char16 msgBuf[512];
        ::StringCchVPrintfW(msgBuf, _countof(msgBuf), fmt, args);

        char16 finalLine[768];
        ::StringCchPrintfW(finalLine, _countof(finalLine), L"[%-7ls:      AOI] %ls\r\n", tag, msgBuf);
        size_t lineLen = ::wcslen(finalLine);

        ::AcquireSRWLockExclusive(GetLogLock(logFile));

        HANDLE hFile = (HANDLE)logFile.hFile;
        HANDLE hConsole = (HANDLE)logFile.hConsole;

        if (hFile != nullptr && hFile != INVALID_HANDLE_VALUE)
        {
            DWORD written;
            ::WriteFile(hFile, finalLine, (DWORD)(lineLen * sizeof(char16)), &written, 0);
            if (flushFile)
                ::FlushFileBuffers(hFile);
        }

        if (hConsole != nullptr && hConsole != INVALID_HANDLE_VALUE)
        {
            CONSOLE_SCREEN_BUFFER_INFO csbi;
            WORD oldAttributes = 0;

            if (::GetConsoleScreenBufferInfo(hConsole, &csbi))
                oldAttributes = csbi.wAttributes;

            ::SetConsoleTextAttribute(hConsole, textCol);

            DWORD written;
            ::WriteConsoleW(hConsole, finalLine, (DWORD)lineLen, &written, 0);

            if (oldAttributes != 0)
                ::SetConsoleTextAttribute(hConsole, oldAttributes);
        }

        ::ReleaseSRWLockExclusive(GetLogLock(logFile));
    }

    void Log(LogFile& logFile, const char16* fmt, ...)
    {
        va_list args; va_start(args, fmt);
        LogV(logFile, L"INFO", FOREGROUND_INTENSITY | FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE, false, fmt, args);
        va_end(args);
    }

    void LogDebug(LogFile& logFile, const char16* fmt, ...)
    {
        va_list args; va_start(args, fmt);
        LogV(logFile, L"DEBUG", FOREGROUND_INTENSITY, false, fmt, args);
        va_end(args);
    }

    void LogWarning(LogFile& logFile, const char16* fmt, ...)
    {
        va_list args; va_start(args, fmt);
        LogV(logFile, L"WARNING", FOREGROUND_INTENSITY | FOREGROUND_RED | FOREGROUND_GREEN, false, fmt, args);
        va_end(args);
    }

    void LogError(LogFile& logFile, const char16* fmt, ...)
    {
        va_list args; va_start(args, fmt);
        LogV(logFile, L"ERROR", FOREGROUND_INTENSITY | FOREGROUND_RED, true, fmt, args);
        va_end(args);
    }
}