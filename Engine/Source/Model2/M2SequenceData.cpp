#include "Engine/Source/Model2/M2SequenceData.h"
#include "Engine/Source/Model2/M2Data.h"
#include <cstring>

namespace {

bool Fits(uint32_t offset, uint32_t count, size_t elementSize, uint32_t size) {
    return elementSize && offset <= size && count <= (size - offset) / elementSize;
}

bool DescriptorOffset(const void* model, uint32_t size, const void* array, uint32_t& offset) {
    const uintptr_t base = reinterpret_cast<uintptr_t>(model);
    const uintptr_t address = reinterpret_cast<uintptr_t>(array);
    if (address < base || address - base > size || size - (address - base) < 8) {
        return false;
    }
    offset = static_cast<uint32_t>(address - base);
    return true;
}

bool RelativeOffset(const void* array, const void* target, uint32_t& offset) {
    const uintptr_t from = reinterpret_cast<uintptr_t>(array);
    const uintptr_t to = reinterpret_cast<uintptr_t>(target);
    if (to >= from) {
        if (to - from > 0x7FFFFFFFu) {
            return false;
        }
        offset = static_cast<uint32_t>(to - from);
    } else {
        if (from - to > 0x80000000u) {
            return false;
        }
        offset = 0u - static_cast<uint32_t>(from - to);
    }
    return true;
}

}

bool M2SequenceLoadState::RememberModelArray(const void* model, const void* array,
    uint32_t count, size_t elementSize, const void* target) {
    if (!count) {
        return true;
    }
    uint32_t descriptor;
    const uintptr_t base = reinterpret_cast<uintptr_t>(model);
    const uintptr_t address = reinterpret_cast<uintptr_t>(target);
    if (!DescriptorOffset(model, m_originalFileSize, array, descriptor) || address < base
        || address - base > m_originalFileSize
        || !Fits(static_cast<uint32_t>(address - base), count, elementSize, m_originalFileSize)) {
        return false;
    }
    uint32_t relative;
    if (!RelativeOffset(array, target, relative)) {
        return false;
    }
    const ArraySource entry{nullptr, m_originalFileSize,
        static_cast<uint32_t>(address - base), count, relative};
    auto inserted = m_arrays.emplace(descriptor, entry);
    return inserted.second || (inserted.first->second.externalBase == nullptr
        && inserted.first->second.sourceOffset == entry.sourceOffset
        && inserted.first->second.count == count);
}

bool M2SequenceLoadState::HasFailed(uint16_t sequence) const {
    return m_failedSequences.find(sequence) != m_failedSequences.end();
}

void M2SequenceLoadState::Reject(const std::vector<uint16_t>& sequences) {
    m_failedSequences.insert(sequences.begin(), sequences.end());
}

M2SequenceRelocation::M2SequenceRelocation(M2SequenceLoadState& state, void* model,
    const void* animation, uint32_t animationSize)
    : m_state(state), m_model(static_cast<uint8_t*>(model)),
      m_animation(static_cast<const uint8_t*>(animation)), m_animationSize(animationSize) {}

bool M2SequenceRelocation::Queue(const void* array, uint32_t count, uint32_t offset, size_t elementSize) {
    m_valid = m_valid && this->Prepare(array, count, offset, elementSize);
    return m_valid;
}

bool M2SequenceRelocation::Prepare(const void* array, uint32_t count, uint32_t offset, size_t elementSize) {
    uint32_t descriptor;
    if (!DescriptorOffset(m_model, m_state.m_originalFileSize, array, descriptor) || !elementSize) {
        return false;
    }
    if (!count) {
        return true;
    }

    const auto known = m_state.m_arrays.find(descriptor);
    const auto pending = m_pending.find(descriptor);
    if (known != m_state.m_arrays.end() || pending != m_pending.end()) {
        const auto& entry = known != m_state.m_arrays.end() ? known->second : pending->second;
        const uint8_t* base = entry.externalBase ? entry.externalBase : m_model;
        uint32_t relative;
        return entry.count == count && Fits(entry.sourceOffset, count, elementSize, entry.sourceSize)
            && RelativeOffset(array, base + entry.sourceOffset, relative)
            && offset == (known != m_state.m_arrays.end() ? relative : entry.sourceOffset);
    }

    const uint8_t* base = m_animation;
    uint32_t size = m_animationSize;
    bool fallback = false;
    if (!base || !Fits(offset, count, elementSize, size)) {
        // Some converted models append bone tracks to M2 while other bones in
        // the same sequence still use .anim. Resolve only this leaf in M2.
        base = m_model;
        size = m_state.m_originalFileSize;
        if (offset < sizeof(M2Data) || !Fits(offset, count, elementSize, size)) {
            return false;
        }
        fallback = true;
    }

    uint32_t relative;
    if (!RelativeOffset(array, base + offset, relative)) {
        return false;
    }
    m_pending.emplace(descriptor, M2SequenceLoadState::ArraySource{
        fallback ? nullptr : m_animation, size, offset, count, relative});
    m_modelFallbacks += fallback ? 1 : 0;
    return true;
}

bool M2SequenceRelocation::Commit() {
    if (!m_valid) {
        return false;
    }
    // Complete allocations and verify descriptors before the first write.
    m_state.m_arrays.reserve(m_state.m_arrays.size() + m_pending.size());
    for (const auto& item : m_pending) {
        uint32_t fields[2];
        std::memcpy(fields, m_model + item.first, sizeof(fields));
        if (fields[0] != item.second.count || fields[1] != item.second.sourceOffset) {
            return false;
        }
    }
    for (const auto& item : m_pending) {
        std::memcpy(m_model + item.first + 4, &item.second.runtimeOffset, sizeof(uint32_t));
    }
    m_state.m_arrays.merge(m_pending);
    return true;
}

bool M2CollectSequenceAliases(const M2Data& data, uint32_t sequence,
    std::vector<uint16_t>& aliases, uint16_t& source) {
    aliases.clear();
    const uint32_t count = data.m_sequences.m_count;
    if (sequence >= count || count > 0xFFFFu) {
        return false;
    }

    uint32_t index = sequence;
    for (uint32_t steps = 0; steps < count; ++steps) {
        if (index >= count) {
            return false;
        }
        aliases.push_back(static_cast<uint16_t>(index));
        index = data.m_sequences[index].m_aliasNext;
        if (index == sequence) {
            // Follow aliases to the real file source, bounded by this ring.
            for (uint16_t alias : aliases) {
                if (!(data.m_sequences[alias].m_flags & 0x40)) {
                    source = alias;
                    return true;
                }
            }
            return false;
        }
    }
    return false;
}
