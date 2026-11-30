#pragma once

#include <mutex>
#include <vector>

namespace cerfcore {

class StateReader;
class StateWriter;

template <typename Source>
class SourceSelection {
public:
    virtual ~SourceSelection() = default;

    void                 Register(Source* src);
    std::vector<Source*> Sources() const;
    Source*              Active() const;
    bool                 SetActive(Source* src);
    bool                 CanCycle() const;
    bool                 CycleNext();
    void                 ReadinessChanged();
    void                 RearmAutoSelect();

protected:
    void SaveSelection(StateWriter& w) const;
    void RestoreSelection(StateReader& r);

    virtual void SelectionChanged() {}

private:
    template <typename Mutate>
    bool Update(Mutate mutate);
    void SelectAutoLocked();
    bool CycleTargetLocked(const Source* s) const;

    mutable std::mutex   selection_mtx_;
    std::vector<Source*> sources_;
    Source*              active_      = nullptr;
    bool                 user_picked_ = false;
};

}
