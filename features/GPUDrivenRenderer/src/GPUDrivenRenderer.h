#pragma once

#include "Feature.h"
#include "FeatureCategories.h"
#include "GPUDrivenRendererSettings.h"
#include "SharedTargets.h"
#include "Render/Raytracing/Runtime.h"

#include <d3d11_4.h>

#include <string>

#include <winrt/base.h>

namespace RE
{
	class BSShadowLight;
}

namespace cs::features
{
	// GPU Driven Renderer through the Creation Engine Raytracing (CERT) runtime: CERT culls on the GPU and draws the
	// depth prepass, the deferred G-buffer and the shadow maps of the geometry it owns, which the game then skips.
	// The game's own lighting runs on the result. Path tracing and global illumination take precedence.
	class GPUDrivenRenderer : public Feature
	{
	public:
		using Settings = gpu_driven_renderer::Settings;

		static GPUDrivenRenderer* GetSingleton();

		std::string_view GetName() const override { return "GPUDrivenRenderer"; }
		std::string_view GetDisplayName() const override { return "GPU Driven Renderer"; }
		std::string GetCategory() const override { return FeatureCategories::kRaytracing; }
		std::string GetFeatureSummary() const override
		{
			return "Culls and draws the depth prepass, G-buffer and shadow maps on the GPU for the game's own lighting. Requires the Creation Engine Raytracing runtime. Path Tracing takes precedence while it is enabled.";
		}

		bool Configure(const toml::table& a_config, std::string& a_error) override;
		void Load() override;
		void OnD3D11Ready(IDXGIAdapter* a_adapter, ID3D11Device* a_device) override;
		void OnEnabledChanged(bool a_enabled) noexcept override;
		void DrawSettings() override;

	private:
		GPUDrivenRenderer() = default;

		settings::LiveSettingsAccess* GetLiveSettings() override { return &_live; }

		// Render-thread phases.
		void OnPreDeferredPrePass();
		void OnPreWorldPrepassBatches();
		void OnShadowLightRendered(const RE::BSShadowLight* a_light);

		[[nodiscard]] bool WantsTrace() const noexcept { return _targets.IsAvailable() && _failure.empty() && IsActive() && IsEnabled(); }
		[[nodiscard]] bool IsServed() const noexcept { return render::raytracing::Runtime::Get().IsServing(render::cert::Mode::kNone) && IsEnabled(); }
		[[nodiscard]] render::cert::Settings BuildSettings() const;
		[[nodiscard]] render::cert::RasterSettings BuildRasterSettings() const;
		void Disable(std::string a_reason) noexcept;

		settings::LiveSettings<gpu_driven_renderer::kSchema> _live{ { .finalize = [](const Settings&) { render::raytracing::Runtime::Get().MarkSettingsDirty(); } } };
		const Settings& _settings = _live.Get();

		gpu_driven_renderer::SharedTargets _targets;
		winrt::com_ptr<ID3D11VertexShader> _fullscreenVS;
		winrt::com_ptr<ID3D11RasterizerState> _rasterizerState;
		winrt::com_ptr<ID3DDeviceContextState> _passState;

		// Why this feature stopped drawing; the runtime reports its own failures.
		std::string _failure;
	};
}
