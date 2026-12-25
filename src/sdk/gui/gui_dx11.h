#pragma once

#include "gui.h"

struct ID3D11Device;

namespace Aoi::Gui
{
    bool Initialize(Handle hwnd, ID3D11Device* device, LogFile* logger = nullptr);
}