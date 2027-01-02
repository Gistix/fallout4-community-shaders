#ifndef FO4_RAYTRACED_SHADOWS_CONSUMER
#define FO4_RAYTRACED_SHADOWS_CONSUMER

// x: sun visibility. w: 0 where nothing was traced, which an unbound mask also reads.
Texture2D<float4> RaytracedShadowMask : register(t114);

// Replaces the cascades, keeping the engine's fade at the shadow distance.
float FO4RaytracedSunShadow(float2 pixel, float3 positionView, float fadeDistanceSquared, float cascadeShadow)
{
	const float4 mask = RaytracedShadowMask.Load(int3(pixel, 0));
	const float distance2 = saturate(dot(positionView, positionView) / fadeDistanceSquared);
	const float distance4 = distance2 * distance2;
	const float distance8 = distance4 * distance4;
	const float shadow = lerp(mask.x, 1.0, distance8 * distance8);
	return mask.w > 0.0 ? shadow : cascadeShadow;
}
#endif
