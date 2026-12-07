// SPDX-License-Identifier: GPL-3.0-only
// Scales the end-of-frame snapshot into the save screenshot target.
Texture2D<float4> Scene : register(t0);
SamplerState LinearSampler : register(s0);

cbuffer ScreenshotCB : register(b0)
{
	float2 InvTargetSize;
	float2 Pad;
};

float4 main(float4 position : SV_Position) : SV_Target
{
	return float4(Scene.SampleLevel(LinearSampler, position.xy * InvTargetSize, 0).rgb, 1.0);
}
