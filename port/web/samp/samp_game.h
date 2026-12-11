// Bridge between SA-MP / open.mp RakNet client and sa_modern CGame loop (Emscripten Web PoC 2).
#pragma once

#if defined(__EMSCRIPTEN__)
bool SampWebIsEnabled();
void SampWebInitPlayer();
void SampWebTick();
#endif
