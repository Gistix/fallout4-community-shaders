// SPDX-License-Identifier: GPL-3.0-only
// Writes one CERT shadow view into the game's shadow map after the light rendered what CERT left to it.
// Drawn inside the view's viewport, which CERT rendered at the same coordinates in its slice; depth tested (LESS).
Texture2DArray<float> ShadowDepth : register(t0);

cbuffer MergeCB : register(b0)
{
	uint Slice;
	uint3 Pad;
};

float main(float4 position : SV_Position) : SV_Depth
{
	const float depth = ShadowDepth.Load(int4(uint2(position.xy), Slice, 0));
	if (depth >= 1.0)
		discard;
	return depth;
}
