#pragma once

#include <windows.h>

namespace nfs::asi_fixture {

using InitializationThread = DWORD (WINAPI*)() noexcept;
using Run = int (WINAPI*)() noexcept;
inline constexpr char initialization_export[] = "GuiFixtureInitializationThread";
inline constexpr char run_export[] = "RunGuiFixture";

} // namespace nfs::asi_fixture
