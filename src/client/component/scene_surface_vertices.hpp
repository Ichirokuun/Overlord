#pragma once
#include "game/assets.hpp"
#include <d3d11.h>
#include <wrl/client.h>
#include <cstring>
#include <span>
#include <vector>

namespace scene_models
{
	// Immutable replacement for a surface's packed vertices: same count, layout and
	// view as the source. Retain the owners with the descriptor that uses them.
	inline bool create_surface_vertices(const game::XSurface& original, std::span<const game::GfxPackedVertex> vertices,
		Microsoft::WRL::ComPtr<ID3D11Buffer>& buffer, Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>& view)
	{
		if (!original.vb0 || vertices.empty() || vertices.size() != original.vertCount) return false;
		D3D11_BUFFER_DESC descriptor{};
		original.vb0->GetDesc(&descriptor);
		const auto bytes = vertices.size_bytes();
		if (descriptor.ByteWidth < bytes) return false;
		D3D11_SHADER_RESOURCE_VIEW_DESC source_view{};
		std::size_t offset{};
		if (original.vb0View)
		{
			original.vb0View->GetDesc(&source_view);
			if (source_view.Buffer.FirstElement)
			{
				// Raw skin streams address 32-bit words; structured streams use
				// their declared stride. Keep a subview's original byte origin.
				if (!descriptor.StructureByteStride && source_view.Format != DXGI_FORMAT_R32_TYPELESS &&
					source_view.Format != DXGI_FORMAT_R32_FLOAT && source_view.Format != DXGI_FORMAT_R32_UINT &&
					source_view.Format != DXGI_FORMAT_R32_SINT) return false;
				const auto element = descriptor.StructureByteStride ? descriptor.StructureByteStride : 4u;
				offset = std::size_t(source_view.Buffer.FirstElement) * element;
				if (offset > descriptor.ByteWidth - bytes) return false;
			}
		}
		std::vector<std::byte> data(descriptor.ByteWidth);
		std::memcpy(data.data() + offset, vertices.data(), bytes);
		descriptor.Usage = D3D11_USAGE_IMMUTABLE;
		descriptor.CPUAccessFlags = 0;
		const D3D11_SUBRESOURCE_DATA initial{data.data(), 0, 0};
		Microsoft::WRL::ComPtr<ID3D11Device> device;
		original.vb0->GetDevice(&device);
		Microsoft::WRL::ComPtr<ID3D11Buffer> created;
		Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> created_view;
		if (FAILED(device->CreateBuffer(&descriptor, &initial, &created)) ||
			(original.vb0View && FAILED(device->CreateShaderResourceView(created.Get(), &source_view, &created_view)))) return false;
		buffer = std::move(created);
		view = std::move(created_view);
		return true;
	}
}
