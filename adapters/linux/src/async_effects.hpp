#pragma once

#include "protocol.hpp"

#include <functional>
#include <memory>

class AsyncEffects {
public:
    explicit AsyncEffects(std::function<void(const serum::Event&)> deliver);
    ~AsyncEffects();

    AsyncEffects(const AsyncEffects&) = delete;
    AsyncEffects& operator=(const AsyncEffects&) = delete;

    bool submit(const serum::Effect& effect);
    void cancel_inactive(const serum::Node& root);
    void cancel_all();

private:
    struct State;
    std::shared_ptr<State> state_;
};
