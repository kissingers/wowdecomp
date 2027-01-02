#ifndef ENGINE_SOURCE_MODEL2_M2SEQUENCEDATA_H
#define ENGINE_SOURCE_MODEL2_M2SEQUENCEDATA_H

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class M2Data;

// Runtime metadata only: on-disk M2 layouts and MPQ contents stay unchanged.
class M2SequenceLoadState {
    friend class M2SequenceRelocation;

    struct ArraySource {
        const uint8_t* externalBase;
        uint32_t sourceSize;
        uint32_t sourceOffset;
        uint32_t count;
        uint32_t runtimeOffset;
    };

    std::unordered_map<uint32_t, ArraySource> m_arrays;
    std::unordered_set<uint16_t> m_failedSequences;

    public:
    const uint32_t m_originalFileSize;

    explicit M2SequenceLoadState(uint32_t fileSize) : m_originalFileSize(fileSize) {}
    bool RememberModelArray(const void* model, const void* array, uint32_t count,
        size_t elementSize, const void* target);
    bool HasFailed(uint16_t sequence) const;
    void Reject(const std::vector<uint16_t>& sequences);
};

// Preflight all leaves and aliases before changing any self-relative offsets.
class M2SequenceRelocation {
    M2SequenceLoadState& m_state;
    uint8_t* m_model;
    const uint8_t* m_animation;
    uint32_t m_animationSize;
    std::unordered_map<uint32_t, M2SequenceLoadState::ArraySource> m_pending;
    uint32_t m_modelFallbacks = 0;
    bool m_valid = true;

    bool Prepare(const void* array, uint32_t count, uint32_t offset, size_t elementSize);

    public:
    M2SequenceRelocation(M2SequenceLoadState& state, void* model,
        const void* animation, uint32_t animationSize);
    bool Queue(const void* array, uint32_t count, uint32_t offset, size_t elementSize);
    bool Commit();
    uint32_t ModelFallbacks() const { return m_modelFallbacks; }
};

bool M2CollectSequenceAliases(const M2Data& data, uint32_t sequence,
    std::vector<uint16_t>& aliases, uint16_t& source);

#endif
