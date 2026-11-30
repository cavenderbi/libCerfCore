#include <cerfcore/host/source_selection.h>

#include <cerfcore/core/utf16.h>
#include <cerfcore/host/keyboard_input.h>
#include <cerfcore/host/pointer_source.h>
#include <cerfcore/state/state_stream.h>

#include <cstdint>
#include <string>

namespace cerfcore {

template <typename Source>
template <typename Mutate>
bool SourceSelection<Source>::Update(Mutate mutate) {
    bool changed = false;
    {
        std::lock_guard<std::mutex> lk(selection_mtx_);
        const Source* before = active_;
        const size_t  count  = sources_.size();
        mutate();
        changed = active_ != before || sources_.size() != count;
    }
    if (changed) SelectionChanged();
    return changed;
}

template <typename Source>
void SourceSelection<Source>::Register(Source* src) {
    Update([&] {
        for (Source* s : sources_)
            if (s == src) return;
        sources_.push_back(src);
        if (!user_picked_) SelectAutoLocked();
    });
}

template <typename Source>
std::vector<Source*> SourceSelection<Source>::Sources() const {
    std::lock_guard<std::mutex> lk(selection_mtx_);
    return sources_;
}

template <typename Source>
Source* SourceSelection<Source>::Active() const {
    std::lock_guard<std::mutex> lk(selection_mtx_);
    return active_;
}

template <typename Source>
bool SourceSelection<Source>::SetActive(Source* src) {
    bool picked = false;
    Update([&] {
        for (Source* s : sources_) {
            if (s != src || !s->SourceReady()) continue;
            active_      = src;
            user_picked_ = true;
            picked       = true;
            return;
        }
    });
    return picked;
}

template <typename Source>
bool SourceSelection<Source>::CycleTargetLocked(const Source* s) const {
    return s != active_ && s->SourceReady();
}

template <typename Source>
bool SourceSelection<Source>::CanCycle() const {
    std::lock_guard<std::mutex> lk(selection_mtx_);
    for (const Source* s : sources_)
        if (CycleTargetLocked(s)) return true;
    return false;
}

template <typename Source>
bool SourceSelection<Source>::CycleNext() {
    return Update([&] {
        const size_t count = sources_.size();
        size_t       start = count;
        for (size_t i = 0; i < count; ++i)
            if (sources_[i] == active_) start = i;
        for (size_t k = 1; k <= count; ++k) {
            Source* s = sources_[(start == count ? k - 1 : start + k) % count];
            if (!CycleTargetLocked(s)) continue;
            active_      = s;
            user_picked_ = true;
            return;
        }
    });
}

template <typename Source>
void SourceSelection<Source>::ReadinessChanged() {
    if (!Update([&] {
            if (!user_picked_) SelectAutoLocked();
        }))
        SelectionChanged();
}

template <typename Source>
void SourceSelection<Source>::RearmAutoSelect() {
    if (!Update([&] {
            user_picked_ = false;
            SelectAutoLocked();
        }))
        SelectionChanged();
}

template <typename Source>
void SourceSelection<Source>::SelectAutoLocked() {
    Source* best_ready = nullptr;
    Source* best_any   = nullptr;
    for (Source* s : sources_) {
        if (!best_any || s->SourcePriority() > best_any->SourcePriority()) best_any = s;
        if (!s->SourceReady()) continue;
        if (!best_ready || s->SourcePriority() > best_ready->SourcePriority()) best_ready = s;
    }
    active_ = best_ready ? best_ready : best_any;
}

template <typename Source>
void SourceSelection<Source>::SaveSelection(StateWriter& w) const {
    std::u16string id;
    bool           picked = false;
    {
        std::lock_guard<std::mutex> lk(selection_mtx_);
        if (active_) id = Utf8ToUtf16(active_->SourceId());
        picked = user_picked_;
    }
    w.Write<uint32_t>("source_id_count", static_cast<uint32_t>(id.size()));
    w.WriteBytes("source_id", id.data(), id.size() * sizeof(char16_t));
    w.Write<uint8_t>("user_picked", picked ? 1u : 0u);
}

template <typename Source>
void SourceSelection<Source>::RestoreSelection(StateReader& r) {
    uint32_t n = 0;
    r.Read("source_id_count", n);
    std::u16string units(n, u'\0');
    r.ReadBytes("source_id", units.data(), n * sizeof(char16_t));
    uint8_t picked = 0;
    r.Read("user_picked", picked);
    const std::string id = Utf16ToUtf8(units);
    Update([&] {
        for (Source* s : sources_) {
            if (s->SourceId() != id) continue;
            active_ = s;
            break;
        }
        user_picked_ = picked != 0;
    });
}

template class SourceSelection<KeyboardInput>;
template class SourceSelection<PointerSource>;

}
