// The parts of the generated SDK (research\sdk, never committed) that the mod uses.
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
// windows.h renames these, and the engine has functions by the same names.
#undef DrawText
#undef GetObject
#undef PlaySound

#pragma warning(push, 0)
#include "SDK/Basic.hpp"
#include "SDK/CoreUObject_classes.hpp"
#include "SDK/CoreUObject_structs.hpp"
#include "SDK/Engine_classes.hpp"
#include "SDK/Engine_structs.hpp"
#include "SDK/AIModule_classes.hpp"
#include "SDK/ReadyOrNot_classes.hpp"
#include "SDK/ReadyOrNot_structs.hpp"
#include "SDK/ReadyOrNot_parameters.hpp"
#include "SDK/UMG_classes.hpp"
#include "SDK/UMG_structs.hpp"
#include "SDK/DynamicCoverSystem_classes.hpp"  // cover points (read only)
#include "SDK/NavigationSystem_classes.hpp"
#include "SDK/FMODStudio_classes.hpp"  // the game's sounds (read only)
#pragma warning(pop)
