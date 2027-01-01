#pragma once

namespace srmd {
const char* EffectorStatus();
void EffectorOpaque(IDirect3DSurface9*, IDirect3DTexture9*, IDirect3DTexture9*);
void EffectorFrame();
void EffectorStop();
}
