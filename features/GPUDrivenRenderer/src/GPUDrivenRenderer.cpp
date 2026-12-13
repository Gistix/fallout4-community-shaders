#include "GPUDrivenRenderer.h"

#include <exception>
#include <format>
#include <utility>

#include "Log.h"
#include "Menu/Section.h"
#include "Menu/SettingsEdit.h"
#include "Render/Engine.h"
#include "Render/RenderHooks.h"
#include "Render/ScopedContextState.h"
#include "Utils/CSUtil.h"

#include <DearModdingUI/Client.h>

namespace cs::features
{
	namespace cert = render::cert;
	namespace raytracing = render::raytracing;

	namespace
	{
		auto* L = cs::log::Get("cs.feature.gpudrivenrenderer");

		constexpr const wchar_t* kFullscreenVSPath = L"Data\\Shaders\\FO4\\FullscreenVS.hlsl";
	}

	GPUDrivenRenderer* GPUDrivenRenderer::GetSingleton()
	{
		static GPUDrivenRenderer instance;
		return &instance;
	}

	bool GPUDrivenRenderer::Configure(const toml::table& a_config, std::string& a_error)
	{
		return _live.Configure(a_config, a_error);
	}

	void GPUDrivenRenderer::Load()
	{
		auto& runtime = raytracing::Runtime::Get();
		std::string error;
		if (!runtime.Load(error)) {
			FailLoad(std::move(error));
			return;
		}
		if (!runtime.Api().HasRaster()) {
			FailLoad("This Creation Engine Raytracing runtime has no GPU Driven Renderer. Update the Creation Engine Raytracing runtime.");
			return;
		}

		// CERT draws ahead of the prepass; the G-buffer goes in before the game's world batches, each shadow view
		// after its light.
		const bool hooked =
			cs::engine::RegisterPreDeferredPrePass(*this, [this] { OnPreDeferredPrePass(); }) &&
			cs::engine::RegisterPreWorldPrepassBatches(*this, [this] { OnPreWorldPrepassBatches(); }) &&
			cs::engine::RegisterPostSunShadowRender(*this, [this] {
				auto* scene = cs::engine::GetWorldShadowSceneNode();
				OnShadowLightRendered(scene ? scene->directionalShadowLight : nullptr);
			}) &&
			cs::engine::RegisterPostLocalShadowLightRender(*this, [this](RE::BSShadowLight& a_light, cs::engine::ShadowLightKind a_kind) {
				if (a_kind == cs::engine::ShadowLightKind::kFrustum)
					OnShadowLightRendered(&a_light);
			});
		if (!hooked) {
			FailLoad("GPU Driven Renderer needs the deferred prepass, world prepass batch and shadow render hooks.");
			return;
		}

		runtime.AddClient({
			.mode = cert::Mode::kNone,
			.executePass = "GPUDrivenRenderer::Execute",
			.wantsTrace = [this] { return WantsTrace(); },
			.buildSettings = [this] { return BuildSettings(); },
			.buildRasterSettings = [this] { return BuildRasterSettings(); },
		});
	}

	void GPUDrivenRenderer::OnD3D11Ready(IDXGIAdapter*, ID3D11Device* a_device)
	{
		const auto& runtime = raytracing::Runtime::Get();
		if (!runtime.Device12())
			return;  // The runtime reports why
		try {
			_fullscreenVS = cs::util::CompileVertexShader("GPUDrivenRenderer/Fullscreen.VS", kFullscreenVSPath);
			if (!_fullscreenVS) {
				Disable("GPU Driven Renderer shaders failed to compile.");
				return;
			}

			D3D11_RASTERIZER_DESC rasterDesc{};
			rasterDesc.FillMode = D3D11_FILL_SOLID;
			rasterDesc.CullMode = D3D11_CULL_NONE;
			rasterDesc.DepthClipEnable = FALSE;
			DX::ThrowIfFailed(a_device->CreateRasterizerState(&rasterDesc, _rasterizerState.put()));

			_passState = cs::render::CreateContextState(a_device);

			if (!_targets.Initialize({ &runtime.Api(), runtime.Device(), runtime.Context(), runtime.Device12(), _fullscreenVS.get(), _rasterizerState.get(), _passState.get() }))
				Disable(_targets.Status());
		} catch (const std::exception& error) {
			Disable(std::format("GPU Driven Renderer setup failed: {}", error.what()));
		}
	}

	cert::Settings GPUDrivenRenderer::BuildSettings() const
	{
		// Nothing is traced: no denoiser, and the path tracing cull stays off (the raster has its own)
		cert::Settings settings{};
		settings.general.denoiser = cert::Denoiser::kNone;
		settings.experimental.pathTracingCull = cert::PTCullMode::kDisabled;
		settings.debug.markers = _settings.DebugMarkers;
		settings.debug.timings = _settings.Timings;
		return settings;
	}

	cert::RasterSettings GPUDrivenRenderer::BuildRasterSettings() const
	{
		cert::RasterSettings settings{};
		settings.enabled = true;
		settings.occlusionCulling = _settings.OcclusionCulling;
		return settings;
	}

	void GPUDrivenRenderer::OnEnabledChanged(bool) noexcept
	{
		raytracing::Runtime::Get().MarkSettingsDirty();
	}

	void GPUDrivenRenderer::Disable(std::string a_reason) noexcept
	{
		_failure = std::move(a_reason);
		L->error("{}", _failure);
		raytracing::Runtime::Get().MarkSettingsDirty();
	}

	void GPUDrivenRenderer::OnPreDeferredPrePass()
	{
		_targets.EndFrame();
		if (!IsServed())
			return;
		try {
			// The raster settings CERT got for this frame (the runtime sent them in its frame setup)
			_targets.ApplySettings(BuildRasterSettings());
			if (!_targets.Prepare())
				return;
			if (!raytracing::Runtime::Get().Trace())
				return;
			_targets.FetchOutputs();
		} catch (const std::exception& error) {
			Disable(std::format("GPU Driven Renderer frame failed: {}", error.what()));
		}
	}

	void GPUDrivenRenderer::OnPreWorldPrepassBatches()
	{
		if (!IsServed())
			return;
		try {
			const auto& runtime = raytracing::Runtime::Get();
			_targets.MergeGBuffer(runtime.Width(), runtime.Height());
		} catch (const std::exception& error) {
			Disable(std::format("GPU Driven Renderer G-buffer merge failed: {}", error.what()));
		}
	}

	void GPUDrivenRenderer::OnShadowLightRendered(const RE::BSShadowLight* a_light)
	{
		if (!IsServed())
			return;
		try {
			_targets.MergeShadows(a_light);
		} catch (const std::exception& error) {
			Disable(std::format("GPU Driven Renderer shadow merge failed: {}", error.what()));
		}
	}

	void GPUDrivenRenderer::DrawSettings()
	{
		const auto& runtime = raytracing::Runtime::Get();
		if (!_failure.empty() || !runtime.IsReady())
			dmui::ui::TextColored(dmui::ui::GetThemeColor(&DMUI_ThemeColors::statusError), "%s", (_failure.empty() ? runtime.Status() : _failure).c_str());
		else if (WantsTrace() && !IsServed())
			dmui::ui::TextColored(dmui::ui::GetThemeColor(&DMUI_ThemeColors::statusWarning), "%s", "Path tracing is using the raytracing runtime; GPU Driven Renderer resumes once it is disabled.");
		else if (IsServed())
			dmui::ui::Text("Status: %s", _targets.Status().c_str());

		settings::SettingsEdit edit{ *this };
		const auto field = edit.Bind(_live);
		if (const ui::Section section{ "gpu-driven-renderer-general", "General" }; section) {
			field(&Settings::OcclusionCulling);
		}
		if (const ui::Section section{ "gpu-driven-renderer-debug", "Debug" }; section) {
			field(&Settings::DebugMarkers);
			field.Choice(&Settings::Timings);
			if (IsServed())
				dmui::ui::Text("Shadow views: %u", _targets.ShadowViewCount());
		}
	}

	namespace
	{
		struct AutoRegister
		{
			AutoRegister() { FeatureManager::Get().Register(GPUDrivenRenderer::GetSingleton()); }
		};
		static AutoRegister _autoRegister;
	}
}
