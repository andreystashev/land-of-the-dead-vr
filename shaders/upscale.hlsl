// FSR 1 integration; AMD's original MIT headers are adjacent to this file.
cbuffer Settings : register(b0) { uint4 C0; uint4 C1; uint4 C2; uint4 C3; float4 Sizes; }
Texture2D<float4> Source : register(t0);
SamplerState LinearClamp : register(s0);
float4 VS(uint id:SV_VertexID):SV_POSITION { return float4((id==2?3:-1),(id==1?3:-1),0,1); }
#if defined(EASU) || defined(RCAS)
#define A_GPU 1
#define A_HLSL 1
#include "ffx_a.h"
#ifdef EASU
#define FSR_EASU_F 1
AF4 FsrEasuRF(AF2 p){return Source.GatherRed(LinearClamp,p);}
AF4 FsrEasuGF(AF2 p){return Source.GatherGreen(LinearClamp,p);}
AF4 FsrEasuBF(AF2 p){return Source.GatherBlue(LinearClamp,p);}
#endif
#ifdef RCAS
#define FSR_RCAS_F 1
AF4 FsrRcasLoadF(ASU2 p){return Source.Load(int3(clamp(p,int2(0,0),int2(Sizes.zw)-1),0));}
void FsrRcasInputF(inout AF1 r,inout AF1 g,inout AF1 b){}
#endif
#include "ffx_fsr1.h"
#endif
float4 PS(float4 position:SV_POSITION):SV_TARGET {
#ifdef EASU
 float3 color;FsrEasuF(color,uint2(position.xy),C0,C1,C2,C3);return float4(color,1);
#elif defined(RCAS)
 float3 color;FsrRcasF(color.r,color.g,color.b,uint2(position.xy),C0);return float4(color,1);
#else
 return float4(Source.SampleLevel(LinearClamp,position.xy/Sizes.zw,0).rgb,1);
#endif
}
