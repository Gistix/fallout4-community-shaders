#pragma once

#include "Render/InteropBridge.h"
#include "Render/Raytracing/CreationEngineRaytracing.h"

#include <d3d11_4.h>
#include <d3d12.h>

#include <array>
#include <cstdint>
#include <memory>
#include <string>

#include <winrt/base.h>

namespace RE
{
	class BSShadowLight;
}

namespace cs::features::gpu_driven_renderer
{
	namespace cert = render::cert;

	// GPU Driven Renderer's shared targets: CERT draws the depth prepass, the deferred G-buffer and the shadow maps
	// of the geometry it owns (the game skips those registrations), and this writes them into the game's targets:
	// the G-buffer and depth before the world prepass batches, each shadow view after its light's shadow render.
	// Runs on the shared raytracing runtime's device, queues and fence.
	class SharedTargets
	{
	public:
		// The runtime's devices and the feature's D3D11 objects, shared by both passes.
		struct Device
		{
			const cert::Api* api = nullptr;
			ID3D11Device5* device11 = nullptr;
			ID3D11DeviceContext4* context11 = nullptr;
			ID3D12Device5* device12 = nullptr;
			ID3D11VertexShader* fullscreenVS = nullptr;
			ID3D11RasterizerState* rasterizerState = nullptr;
			ID3DDeviceContextState* passState = nullptr;
		};

		static constexpr std::uint32_t kGBufferTargets = 6;

		// D3D11 device thread; false when the shaders failed or CERT has no raster exports.
		bool Initialize(const Device& a_device);
		[[nodiscard]] bool IsAvailable() const noexcept { return _initialized; }

		// What the runtime sends CERT this frame.
		void ApplySettings(const cert::RasterSettings& a_settings);

		// Render thread, before CERT's Execute: (re)creates and hands CERT the shared targets.
		// True when CERT draws this frame.
		bool Prepare();
		// After Execute: the shadow views CERT drew this frame.
		void FetchOutputs();
		void EndFrame() noexcept;

		// Inside the deferred prepass, before the world batches. Also records the engine's G-buffer formats.
		void MergeGBuffer(std::uint32_t a_width, std::uint32_t a_height);
		// After a light's shadow render: the views CERT drew for it.
		void MergeShadows(const RE::BSShadowLight* a_light);

		[[nodiscard]] const std::string& Status() const noexcept { return _status; }
		[[nodiscard]] std::uint32_t ShadowViewCount() const noexcept { return _outputs.shadowViewCount; }

	private:
		using SharedTexture = render::SharedD3D11D3D12Texture;

		struct TargetShape
		{
			std::uint32_t width = 0;
			std::uint32_t height = 0;
			std::uint32_t arraySize = 0;
			DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
			bool operator==(const TargetShape&) const = default;
		};

		[[nodiscard]] std::unique_ptr<SharedTexture> CreateShared(const TargetShape& a_shape, UINT a_bindFlags, std::string_view a_name) const;
		[[nodiscard]] bool EnsureTargets();
		[[nodiscard]] TargetShape MainDepthShape() const;
		[[nodiscard]] TargetShape ShadowDepthShape() const;
		void SendTargets();

		Device _device;
		bool _initialized = false;

		cert::RasterSettings _settings;

		winrt::com_ptr<ID3D11PixelShader> _mergeGBufferPS;
		winrt::com_ptr<ID3D11PixelShader> _mergeShadowPS;
		winrt::com_ptr<ID3D11DepthStencilState> _depthLessState;
		winrt::com_ptr<ID3D11Buffer> _mergeCB;

		// The engine's prepass targets as last bound; the shared G-buffer follows them.
		std::array<TargetShape, kGBufferTargets> _engineGBuffer{};
		std::array<TargetShape, kGBufferTargets> _gbufferShapes{};
		std::array<std::unique_ptr<SharedTexture>, kGBufferTargets> _gbuffer;
		TargetShape _depthShape;
		std::unique_ptr<SharedTexture> _depth;
		TargetShape _shadowShape;
		std::unique_ptr<SharedTexture> _shadowDepth;

		cert::RasterOutputs _outputs;
		// CERT drew into the shared targets this frame.
		bool _frameActive = false;
		bool _loggedLayout = false;
		std::string _status = "Waiting for the first world frame.";
	};
}
