#pragma once

#include "renderer/dx11/pass.hpp"
#include "target.hpp"

#include <memory>

namespace nfs::overlay {

class Capture {
public:
    Capture(HWND target, IDXGIDevice& dxgi);
    ~Capture();
    Capture(const Capture&) = delete;
    Capture& operator=(const Capture&) = delete;

    [[nodiscard]] ID3D11ShaderResourceView* sample(ID3D11Device& device, ID3D11DeviceContext& context,
                                                   const WindowGeometry& geometry);
    [[nodiscard]] unsigned long long frames() const;

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace nfs::overlay
