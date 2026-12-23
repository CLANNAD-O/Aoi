#pragma once

#include "gui.h"

struct ID3D11Device;

namespace Aoi::Gui
{
    void Initialize(Handle hwnd, ID3D11Device* device, LogFile* logger = nullptr);
}