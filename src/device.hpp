#pragma once

#include "popup.hpp"

#include <fbink.h>
#include <memory>
#include <optional>

class Framebuffer {
public:
    Framebuffer();
    ~Framebuffer();
    Framebuffer(const Framebuffer&) = delete;
    Framebuffer& operator=(const Framebuffer&) = delete;

    const FBInkState& state() const { return state_; }
    bool updateState();
    void present(const TranslationPopup& popup);
    void restore();

private:
    void discardSnapshot() noexcept;

    int descriptor_;
    FBInkConfig config_{};
    FBInkState state_{};
    FBInkDump snapshot_{};
    Rectangle snapshotBounds_{};
};

class ModalInput {
public:
    ModalInput(const Settings::Input& settings, const FBInkState& screen);
    ~ModalInput();

    void setScreen(const FBInkState& screen);
    std::optional<Gesture> waitForGesture(int timeoutMilliseconds);

private:
    struct Devices;
    std::unique_ptr<Devices> devices_;
};
