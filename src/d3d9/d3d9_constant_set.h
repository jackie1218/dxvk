#pragma once

#include "d3d9_caps.h"
#include "d3d9_constant_buffer.h"
#include "d3d9_constant_copy.h"
#include "d3d9_constant_layout.h"

#include "../util/util_vector.h"

#include <cstdint>

namespace dxvk {

  // We make an assumption later based on the packing of this struct for copying.
  struct D3D9ShaderConstantsVSSoftware {
    Vector4i iConsts[caps::MaxOtherConstantsSoftware];
    Vector4  fConsts[caps::MaxFloatConstantsSoftware];
    uint32_t bConsts[caps::MaxOtherConstantsSoftware / 32];
  };

  struct D3D9ShaderConstantsVSHardware {
    Vector4i iConsts[caps::MaxOtherConstants];
    Vector4  fConsts[caps::MaxFloatConstantsVS];
    uint32_t bConsts[1];
  };

  struct D3D9ShaderConstantsPS {
    Vector4i iConsts[caps::MaxOtherConstants];
    Vector4  fConsts[caps::MaxSM3FloatConstantsPS];
    uint32_t bConsts[1];
  };

  enum D3D9ConstantDirtyBit : uint8_t {
    D3D9ConstantDirtyStatic  = 1u << 0u,
    D3D9ConstantDirtyDynamic = 1u << 1u,
    D3D9ConstantDirtyAll     = D3D9ConstantDirtyStatic | D3D9ConstantDirtyDynamic,
  };

  struct D3D9ConstantSets {
    static inline const D3D9ShaderConstantsInfo EmptyConstantsInfo = {};

    D3D9ConstantLayout              layout;
    const D3D9ShaderConstantsInfo*  shaderConstantsInfo = &EmptyConstantsInfo;
    uint8_t                         dirtyMask = D3D9ConstantDirtyAll;
    uint32_t                        changedFloatCount = 0u;
    uint32_t                        changedIntCount   = 0u;
    uint32_t                        changedBoolCount  = 0u;
  };

}
