// SPDX-License-Identifier: GPL-3.0-only
// Writes CERT's GPU driven G-buffer and depth into the game's prepass targets, before the game draws what CERT left
// to it. Depth tested (LESS) against the game's Z-prepass, so either side wins per pixel.
// Outputs follow the deferred prepass MRT order: albedo, normal, material, auxA, specTint, motion vectors.
Texture2D<float4> Albedo : register(t0);
Texture2D<float4> Normal : register(t1);
Texture2D<float4> Material : register(t2);
Texture2D<float4> AuxA : register(t3);
Texture2D<float4> SpecTint : register(t4);
Texture2D<float4> MotionVectors : register(t5);
Texture2D<float> Depth : register(t6);

cbuffer MergeCB : register(b0)
{
	uint2 RenderExtent;
	float2 Pad;
};

struct PSOut
{
	float4 albedo: SV_Target0;
	float4 normal: SV_Target1;
	float4 material: SV_Target2;
	float4 auxA: SV_Target3;
	float4 specTint: SV_Target4;
	float4 motionVectors: SV_Target5;
	float depth: SV_Depth;
};

PSOut main(float4 position : SV_Position)
{
	const int3 pixel = int3(min(uint2(position.xy), RenderExtent - 1), 0);

	// Cleared to the far plane where CERT drew nothing
	const float depth = Depth.Load(pixel);
	if (depth >= 1.0)
		discard;

	PSOut o;
	o.albedo = Albedo.Load(pixel);
	o.normal = Normal.Load(pixel);
	o.material = Material.Load(pixel);
	o.auxA = AuxA.Load(pixel);
	o.specTint = SpecTint.Load(pixel);
	o.motionVectors = MotionVectors.Load(pixel);
	o.depth = depth;
	return o;
}
