#include "RaytracedShadows.h"

#include <utility>

#include "Render/FeatureShaderBindings.h"
#include "Render/Raytracing/ClientSettingsUI.h"
#include "Render/RenderHooks.h"
#include "Render/ShaderInjection.h"
#include "Render/SubstrateSlots.h"

namespace cs::features
{
	namespace cert = render::cert;
	namespace raytracing = render::raytracing;

	RaytracedShadows* RaytracedShadows::GetSingleton()
	{
		static RaytracedShadows instance;
		return &instance;
	}

	bool RaytracedShadows::Configure(const toml::table& a_config, std::string& a_error)
	{
		return _live.Configure(a_config, a_error);
	}

	void RaytracedShadows::Load()
	{
		auto& runtime = raytracing::Runtime::Get();
		std::string error;
		if (!runtime.Load(error)) {
			FailLoad(std::move(error));
			return;
		}
		if (!runtime.SupportsShadowMask()) {
			FailLoad("This Creation Engine Raytracing version has no ray traced shadows. Update it to use them.");
			return;
		}
		if (!cs::engine::RegisterFeatureShaderBindings(*this, [this](engine::ShaderReplacementRegistration& registration) {
				registration.bind = [this](ID3D11DeviceContext* a_context) {
					cs::engine::BindInjectionShaderResources(a_context, cs::render::kRaytracedShadowsSlot, 1, &_mask);
				};
				registration.bindWhileDisabled = true;
			})) {
			FailLoad("Ray Traced Shadows could not register its light shader.");
			return;
		}
		if (!cs::engine::RegisterPostSunShadowRender(*this, [this] { OnSunShadowRender(); }) ||
			!cs::engine::RegisterPreDeferredLightsImpl(*this, [this] { _mask = nullptr; })) {
			FailLoad("Ray Traced Shadows needs the sun shadow and deferred lights render hooks.");
			return;
		}

		runtime.AddClient({
			.mode = cert::Mode::kNone,
			.executePass = "RaytracedShadows::Execute",
			.wantsTrace = [this] { return IsHealthy() && IsEnabled(); },
			.buildSettings = [this] { return BuildSettings(); },
		});
	}

	cert::Settings RaytracedShadows::BuildSettings() const
	{
		cert::Settings settings{};
		settings.general.denoiser = cert::Denoiser::kNone;
		settings.general.raytracedShadows = true;
		settings.experimental.pathTracingCull = cert::PTCullMode::kDisabled;
		settings.experimental.renderGrass = _settings.Grass;
		settings.volumetric.enabled = false;
		return settings;
	}

	void RaytracedShadows::OnEnabledChanged(bool) noexcept
	{
		raytracing::Runtime::Get().MarkSettingsDirty();
	}

	void RaytracedShadows::OnSunShadowRender()
	{
		auto& runtime = raytracing::Runtime::Get();
		if (IsEnabled() && runtime.IsServing(cert::Mode::kNone))
			_mask = runtime.TraceShadowMask();
	}

	void RaytracedShadows::DrawSettings()
	{
		settings::SettingsEdit edit{ *this };
		const auto field = edit.Bind(_live);
		const auto& runtime = raytracing::Runtime::Get();
		if (!runtime.IsReady())
			dmui::ui::TextColored(dmui::ui::GetThemeColor(&DMUI_ThemeColors::statusError), "%s", runtime.Status().c_str());
		field(&Settings::Grass);
	}

	static AutoRegister<RaytracedShadows> _autoRegister;
}
