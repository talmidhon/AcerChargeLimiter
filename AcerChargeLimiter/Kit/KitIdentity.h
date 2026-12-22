#pragma once
// נוצר מ-kit.json. לא עורכים כאן.
#include "Native/KitCore.h"

namespace Kit
{
    inline App Identity(std::wstring version) { return { L"AcerChargeLimiter", L"talmidhon/AcerChargeLimiter", L"AcerChargeLimiter_Setup.exe", std::move(version) }; }
}
