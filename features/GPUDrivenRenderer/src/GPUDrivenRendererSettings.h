#pragma once

#include "Render/Raytracing/ClientSettings.h"

#include <tuple>

namespace cs::features::gpu_driven_renderer
{
	namespace cert = render::cert;

	struct Settings
	{
		bool OcclusionCulling = true;

		bool DebugMarkers = true;
		cert::TimingMode Timings = cert::TimingMode::kDisabled;
	};

	inline constexpr settings::Schema kSchema{
		std::tuple{
			settings::Field{ "OcclusionCulling", "Occlusion Culling", &Settings::OcclusionCulling }.Help("Two pass HiZ occlusion culling of the main view."),
			settings::Field{ "DebugMarkers", "Debug Markers", &Settings::DebugMarkers }.Help("GPU markers for captures."),
			settings::ChoiceField{ "Timings", "Timings", &Settings::Timings, render::raytracing::kTimingModes }.Help("CERT pass timings in its log.") }
	};
}
