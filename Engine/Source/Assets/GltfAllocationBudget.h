#pragma once

// The bytes of arrays one glTF load may size from a file's accessors. A buffer view bounds an
// accessor's count by the file's bytes and OpenGltfDocument bounds the count of an accessor without
// one, but each primitive, morph target and animation channel that reads an accessor sizes its own
// arrays from it: a file that shares one accessor among N readers costs N copies of it.

#include "Types/Types.h"

#include <filesystem>
#include <string>

struct cgltf_accessor;
struct cgltf_data;

namespace GameEngine
{

/// What a glTF load may size from one file: kDerivedBytesPerFileByte (64) times the bytes of its JSON and data buffers, plus kDerivedBytesAllowance (256 MiB).
/// A loader charges every array it sizes from an accessor before it sizes any, and refuses the file at the first charge that does not fit.
/// Sizes saturate, so where size_t is 32 bits (wasm32) no budget passes about 4 GiB.
class GltfAllocationBudget
{
public:
    /// The budget of `document`, loaded from `gltfPath`, beside which its external buffers resolve.
    GltfAllocationBudget(const cgltf_data& document, const std::filesystem::path& gltfPath);

    /// Charges `elementCount` elements of `accessor` at `bytesPerElement` bytes each. A charge that does not fit charges nothing.
    /// @return Empty when the charge fits; otherwise the reason, worded to follow a reader's description such as
    ///         "primitive 3 of mesh 0 has an accessor for POSITION ", with the fix in the file's data.
    std::string Charge(const cgltf_accessor& accessor, size_t elementCount, size_t bytesPerElement);

    /// Charges the `bytes` that one EXT_meshopt_compression buffer view decodes to. A charge that does not fit charges nothing.
    /// @return Empty when the charge fits; otherwise the reason, worded to follow "buffer view N ".
    std::string ChargeDecodedBytes(size_t bytes);

private:
    const cgltf_data& m_Document;
    size_t m_FileBytes = 0;
    size_t m_Budget = 0;
    size_t m_Charged = 0;
};

} // namespace GameEngine
