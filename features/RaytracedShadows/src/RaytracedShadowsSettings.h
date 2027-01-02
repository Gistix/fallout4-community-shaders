#pragma once

#include "Settings/SettingsSchema.h"

#include <tuple>

namespace cs::features::raytraced_shadows
{
	struct Settings
	{
		bool Grass = false;
	};

	inline constexpr settings::Schema kSchema{
		std::tuple{
			settings::Field{ "Grass", "Grass Shadows", &Settings::Grass }.Help("Grass casts sun shadows too. Slower.") }
	};
}
