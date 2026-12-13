#include "SharedTargets.h"

#include <algorithm>
#include <format>
#include <span>
#include <stdexcept>
#include <utility>

#include "Log.h"
#include "Render/Annotation.h"
#include "Render/Engine.h"
#include "Render/ScopedContextState.h"
#include "Utils/CSUtil.h"

namespace cs::features::gpu_driven_renderer
{
	namespace
	{
		auto* L = cs::log::Get("cs.feature.gpudrivenrenderer");

		constexpr const wchar_t* kMergeGBufferPath = L"Data\\Shaders\\FO4\\GPUDrivenRenderer\\RasterMergeGBufferPS.hlsl";
		constexpr const wchar_t* kMergeShadowPath = L"Data\\Shaders\\FO4\\GPUDrivenRenderer\\RasterMergeShadowPS.hlsl";

		// Deferred prepass MRT order (DFPrepass.hlsl)
		constexpr std::array<const char*, SharedTargets::kGBufferTargets> kGBufferNames{
			"GPUDrivenRenderer/Albedo", "GPUDrivenRenderer/Normal", "GPUDrivenRenderer/Material",
			"GPUDrivenRenderer/AuxA", "GPUDrivenRenderer/SpecTint", "GPUDrivenRenderer/MotionVectors"
		};

		// Sun cascades, and the spot light maps CERT may draw next to them
		constexpr std::uint32_t kMaxSunSlices = 4;
		constexpr std::uint32_t kLocalSlices = 4;

		struct MergeConstants
		{
			std::uint32_t values[4];
		};
	}

	bool SharedTargets::Initialize(const Device& a_device)
	{
		_device = a_device;
		if (!_device.api || !_device.api->HasRaster()) {
			_status = "This Creation Engine Raytracing runtime has no GPU Driven Renderer.";
			return false;
		}

		_mergeGBufferPS = cs::util::CompilePixelShader("GPUDrivenRenderer/RasterMergeGBuffer.PS", kMergeGBufferPath);
		_mergeShadowPS = cs::util::CompilePixelShader("GPUDrivenRenderer/RasterMergeShadow.PS", kMergeShadowPath);
		if (!_mergeGBufferPS || !_mergeShadowPS) {
			_status = "GPU Driven Renderer shaders failed to compile.";
			return false;
		}

		// CERT's depth only lands where it is closer than what the game drew
		D3D11_DEPTH_STENCIL_DESC depthDesc{};
		depthDesc.DepthEnable = TRUE;
		depthDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
		depthDesc.DepthFunc = D3D11_COMPARISON_LESS;
		DX::ThrowIfFailed(_device.device11->CreateDepthStencilState(&depthDesc, _depthLessState.put()));

		D3D11_BUFFER_DESC bufferDesc{};
		bufferDesc.ByteWidth = sizeof(MergeConstants);
		bufferDesc.Usage = D3D11_USAGE_DEFAULT;
		bufferDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
		DX::ThrowIfFailed(_device.device11->CreateBuffer(&bufferDesc, nullptr, _mergeCB.put()));

		_initialized = true;
		return true;
	}

	void SharedTargets::ApplySettings(const cert::RasterSettings& a_settings)
	{
		if (!_initialized)
			return;
		_settings = a_settings;
		if (!_settings.enabled) {
			_frameActive = false;
			_outputs = {};
		}
	}

	std::unique_ptr<SharedTargets::SharedTexture> SharedTargets::CreateShared(const TargetShape& a_shape, UINT a_bindFlags, std::string_view a_name) const
	{
		D3D11_TEXTURE2D_DESC desc{};
		desc.Width = a_shape.width;
		desc.Height = a_shape.height;
		desc.MipLevels = 1;
		desc.ArraySize = a_shape.arraySize;
		desc.Format = a_shape.format;
		desc.SampleDesc = { 1, 0 };
		desc.Usage = D3D11_USAGE_DEFAULT;
		desc.BindFlags = a_bindFlags;
		auto texture = SharedTexture::Create(_device.device11, _device.device12, desc, a_name);
		if (!texture)
			throw std::runtime_error(std::format("could not create {}", a_name));
		return texture;
	}

	SharedTargets::TargetShape SharedTargets::MainDepthShape() const
	{
		auto* texture = cs::engine::GetDepthStencilTexture(RE::BSGraphics::DepthStencilTargetID::kMain);
		if (!texture)
			return {};
		D3D11_TEXTURE2D_DESC desc{};
		texture->GetDesc(&desc);
		return { desc.Width, desc.Height, 1, DXGI_FORMAT_R32_FLOAT };
	}

	SharedTargets::TargetShape SharedTargets::ShadowDepthShape() const
	{
		// Sized after the sun's shadow target; spot maps in a larger target are clipped to it
		auto* scene = cs::engine::GetWorldShadowSceneNode();
		const auto* sun = scene ? scene->directionalShadowLight : nullptr;
		if (!sun || !sun->shadowMapData || !sun->shadowMapCount)
			return {};
		auto* texture = cs::engine::GetDepthStencilTexture(static_cast<RE::BSGraphics::DepthStencilTargetID>(sun->shadowMapData[0].depthStencilTarget));
		if (!texture)
			return {};
		D3D11_TEXTURE2D_DESC desc{};
		texture->GetDesc(&desc);
		const std::uint32_t slices = std::min(sun->shadowMapCount, kMaxSunSlices) + kLocalSlices;
		return { desc.Width, desc.Height, slices, DXGI_FORMAT_R32_FLOAT };
	}

	bool SharedTargets::EnsureTargets()
	{
		// The G-buffer follows the engine's prepass formats, known once a world prepass ran
		if (std::ranges::any_of(_engineGBuffer, [](const TargetShape& a_shape) { return a_shape.format == DXGI_FORMAT_UNKNOWN; }))
			return false;

		const auto depthShape = MainDepthShape();
		if (!depthShape.width)
			return false;

		bool changed = false;
		const auto replace = [&](std::unique_ptr<SharedTexture>& a_texture, TargetShape& a_current, const TargetShape& a_shape, UINT a_bindFlags, std::string_view a_name) {
			if (a_texture && a_current == a_shape)
				return;
			// CERT may still hold the old one until it rewraps
			render::InteropBridge::Retain(a_texture);
			a_texture = CreateShared(a_shape, a_bindFlags, a_name);
			a_current = a_shape;
			changed = true;
		};

		for (std::uint32_t i = 0; i < kGBufferTargets; i++)
			replace(_gbuffer[i], _gbufferShapes[i], _engineGBuffer[i], D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, kGBufferNames[i]);

		replace(_depth, _depthShape, depthShape, D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE, "GPUDrivenRenderer/Depth");

		// Without a sun yet the previous array stays; CERT draws no shadow views without one
		if (const auto shadowShape = ShadowDepthShape(); shadowShape.width)
			replace(_shadowDepth, _shadowShape, shadowShape, D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE, "GPUDrivenRenderer/ShadowDepth");

		if (changed) {
			SendTargets();
			L->info("shared targets: G-buffer {}x{}, depth {}x{}, shadow depth {}x{}x{}", _gbufferShapes[0].width, _gbufferShapes[0].height,
				_depthShape.width, _depthShape.height, _shadowShape.width, _shadowShape.height, _shadowShape.arraySize);
		}
		return true;
	}

	void SharedTargets::SendTargets()
	{
		const auto resource = [](const std::unique_ptr<SharedTexture>& a_texture) -> void* { return a_texture ? a_texture->resource12.get() : nullptr; };
		cert::RasterTargets targets{};
		targets.albedo = resource(_gbuffer[0]);
		targets.normal = resource(_gbuffer[1]);
		targets.material = resource(_gbuffer[2]);
		targets.auxA = resource(_gbuffer[3]);
		targets.specTint = resource(_gbuffer[4]);
		targets.motionVectors = resource(_gbuffer[5]);
		targets.depth = resource(_depth);
		targets.shadowDepth = resource(_shadowDepth);
		_device.api->SetRasterTargets(targets);
	}

	bool SharedTargets::Prepare()
	{
		_frameActive = false;
		_outputs = {};
		if (!_initialized || !_settings.enabled)
			return false;
		if (!EnsureTargets()) {
			_status = "Waiting for the first world prepass.";
			return false;
		}
		_status = "Active.";
		return true;
	}

	void SharedTargets::FetchOutputs()
	{
		_device.api->GetRasterOutputs(_outputs);
		_outputs.shadowViewCount = std::min(_outputs.shadowViewCount, cert::kMaxRasterShadowViews);
		_frameActive = true;
	}

	void SharedTargets::EndFrame() noexcept
	{
		_frameActive = false;
	}

	void SharedTargets::MergeGBuffer(std::uint32_t a_width, std::uint32_t a_height)
	{
		if (!_initialized || !_settings.enabled)
			return;

		auto* context = _device.context11;

		// The engine's bindings, read before the pass swaps in its own state
		std::array<ID3D11RenderTargetView*, kGBufferTargets> rtvs{};
		ID3D11DepthStencilView* dsv = nullptr;
		context->OMGetRenderTargets(kGBufferTargets, rtvs.data(), &dsv);
		std::array<winrt::com_ptr<ID3D11RenderTargetView>, kGBufferTargets> heldRTVs;
		for (std::uint32_t i = 0; i < kGBufferTargets; i++)
			heldRTVs[i].attach(rtvs[i]);
		winrt::com_ptr<ID3D11DepthStencilView> heldDSV;
		heldDSV.attach(dsv);

		bool complete = dsv != nullptr;
		for (std::uint32_t i = 0; i < kGBufferTargets && complete; i++) {
			if (!rtvs[i]) {
				complete = false;
				break;
			}
			D3D11_RENDER_TARGET_VIEW_DESC viewDesc{};
			rtvs[i]->GetDesc(&viewDesc);
			winrt::com_ptr<ID3D11Resource> resource;
			rtvs[i]->GetResource(resource.put());
			const auto texture = resource.try_as<ID3D11Texture2D>();
			if (!texture) {
				complete = false;
				break;
			}
			D3D11_TEXTURE2D_DESC desc{};
			texture->GetDesc(&desc);
			_engineGBuffer[i] = { desc.Width, desc.Height, 1, viewDesc.Format };
		}
		if (!complete) {
			if (!std::exchange(_loggedLayout, true))
				L->warn("world prepass has fewer than {} render targets or no depth bound; G-buffer merge skipped", kGBufferTargets);
			return;
		}

		// CERT drew into the targets matching the engine's
		if (!_frameActive || _gbufferShapes != _engineGBuffer || !_depth)
			return;

		cs::render::annotation::ScopedEvent event("GPUDrivenRenderer::MergeGBuffer");
		cs::render::ScopedContextState scope(context, _device.passState);

		const MergeConstants constants{ { a_width, a_height, 0, 0 } };
		context->UpdateSubresource(_mergeCB.get(), 0, nullptr, &constants, 0, 0);

		D3D11_VIEWPORT viewport{};
		viewport.Width = static_cast<float>(a_width);
		viewport.Height = static_cast<float>(a_height);
		viewport.MaxDepth = 1.0f;
		context->RSSetViewports(1, &viewport);
		context->RSSetState(_device.rasterizerState);
		context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
		context->OMSetRenderTargets(kGBufferTargets, rtvs.data(), dsv);
		context->OMSetDepthStencilState(_depthLessState.get(), 0);
		context->VSSetShader(_device.fullscreenVS, nullptr, 0);
		context->PSSetShader(_mergeGBufferPS.get(), nullptr, 0);
		std::array<ID3D11ShaderResourceView*, kGBufferTargets + 1> srvs{};
		for (std::uint32_t i = 0; i < kGBufferTargets; i++)
			srvs[i] = _gbuffer[i]->srv11.get();
		srvs[kGBufferTargets] = _depth->srv11.get();
		context->PSSetShaderResources(0, static_cast<UINT>(srvs.size()), srvs.data());
		auto* buffer = _mergeCB.get();
		context->PSSetConstantBuffers(0, 1, &buffer);
		context->Draw(3, 0);
	}

	void SharedTargets::MergeShadows(const RE::BSShadowLight* a_light)
	{
		if (!_frameActive || !a_light || !_shadowDepth)
			return;

		const auto views = std::span(_outputs.shadowViews, _outputs.shadowViewCount);
		if (std::ranges::none_of(views, [&](const cert::RasterShadowView& a_view) { return a_view.light == a_light; }))
			return;

		auto* context = _device.context11;
		cs::render::annotation::ScopedEvent event("GPUDrivenRenderer::MergeShadows");
		cs::render::ScopedContextState scope(context, _device.passState);

		context->RSSetState(_device.rasterizerState);
		context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
		context->OMSetDepthStencilState(_depthLessState.get(), 0);
		context->VSSetShader(_device.fullscreenVS, nullptr, 0);
		context->PSSetShader(_mergeShadowPS.get(), nullptr, 0);
		auto* srv = _shadowDepth->srv11.get();
		context->PSSetShaderResources(0, 1, &srv);
		auto* buffer = _mergeCB.get();
		context->PSSetConstantBuffers(0, 1, &buffer);

		for (const auto& view : views) {
			if (view.light != a_light)
				continue;

			auto* target = cs::engine::ResolveDepthStencilTarget(static_cast<RE::BSGraphics::DepthStencilTargetID>(view.depthStencilTarget));
			if (!target || view.arraySlice >= std::size(target->dsView) || !target->dsView[view.arraySlice])
				continue;
			auto* dsv = reinterpret_cast<ID3D11DepthStencilView*>(target->dsView[view.arraySlice]);

			const MergeConstants constants{ { view.slice, 0, 0, 0 } };
			context->UpdateSubresource(_mergeCB.get(), 0, nullptr, &constants, 0, 0);

			D3D11_VIEWPORT viewport{};
			viewport.TopLeftX = static_cast<float>(view.viewport[0]);
			viewport.TopLeftY = static_cast<float>(view.viewport[2]);
			viewport.Width = static_cast<float>(view.viewport[1] - view.viewport[0]);
			viewport.Height = static_cast<float>(view.viewport[3] - view.viewport[2]);
			viewport.MaxDepth = 1.0f;
			context->RSSetViewports(1, &viewport);
			context->OMSetRenderTargets(0, nullptr, dsv);
			context->Draw(3, 0);
		}
	}
}
