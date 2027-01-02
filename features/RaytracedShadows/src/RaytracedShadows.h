#pragma once

#include "Feature.h"
#include "FeatureCategories.h"
#include "RaytracedShadowsSettings.h"
#include "Render/Raytracing/Runtime.h"
#include "ShaderDefines.h"

#include <d3d11_4.h>

#include <string>

namespace cs::features
{
	// Sun shadows traced by the Creation Engine Raytracing (CERT) runtime. They replace the cascades in the
	// deferred sun pass. CERT drops their casters, so other cascade readers see full sun.
	class RaytracedShadows : public ShaderFeature<raytraced_shadows_shader::kShaderDefines>
	{
	public:
		using Settings = raytraced_shadows::Settings;

		static RaytracedShadows* GetSingleton();

		std::string_view GetName() const override { return "RaytracedShadows"; }
		std::string_view GetDisplayName() const override { return "Ray Traced Shadows"; }
		std::string GetCategory() const override { return FeatureCategories::kRaytracing; }
		std::string GetFeatureSummary() const override
		{
			return "Sharp, accurate sun shadows by tracing rays. Needs the Creation Engine Raytracing mod and a ray tracing GPU. Path Tracing replaces it while on.";
		}

		bool Configure(const toml::table& a_config, std::string& a_error) override;
		void Load() override;
		void OnEnabledChanged(bool a_enabled) noexcept override;
		void DrawSettings() override;

	private:
		RaytracedShadows() = default;

		settings::LiveSettingsAccess* GetLiveSettings() override { return &_live; }

		// The sun's cascades rendered, so its light draws next and samples the mask.
		void OnSunShadowRender();
		[[nodiscard]] render::cert::Settings BuildSettings() const;

		settings::LiveSettings<raytraced_shadows::kSchema> _live{ { .finalize = [](const Settings&) { render::raytracing::Runtime::Get().MarkSettingsDirty(); } } };
		const Settings& _settings = _live.Get();

		// Render thread; null unless this frame's mask was traced.
		ID3D11ShaderResourceView* _mask = nullptr;
	};
}
