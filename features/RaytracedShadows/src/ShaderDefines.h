#pragma once
#include "Render/ShaderDefineProvider.h"

namespace cs::features::raytraced_shadows_shader
{
	inline const engine::ShaderDefineDeclaration kShaderDefines{
		"RAYTRACED_SHADOWS", { engine::ShaderInjectionTarget::kBsdfLight }
	};

	inline const engine::RegisterShaderContribution kRegisterShaderContribution{ "RaytracedShadows", kShaderDefines };
}
