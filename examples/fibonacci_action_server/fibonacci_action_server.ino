/*
    This file is part of the Arduino_RouterBridge_ROS library.

    Copyright (c) Arduino s.r.l. and/or its affiliated companies

    This Source Code Form is subject to the terms of the Mozilla Public
    License, v. 2.0. If a copy of the MPL was not distributed with this
    file, You can obtain one at http://mozilla.org/MPL/2.0/.

*/

#include <Arduino_RouterBridge_ROS.h>
#include <example_interfaces/action/Fibonacci.h>

using Fibonacci = example_interfaces::action::Fibonacci;
using GoalHandleFibonacci = ros2ino_action::ServerGoalHandle<Fibonacci>;

struct FibState {
    GoalHandleFibonacci* handle = nullptr;
    int32_t target_order = 0;
    int32_t step = 0;
    unsigned long last_step_ms = 0;
    std::vector<int32_t> sequence;
};

FibState g_state;
ros2ino::Node* g_node = nullptr;

ros2ino_action::GoalResponse handle_goal(
    const ros2ino_action::GoalUUID& uuid,
    const Fibonacci::Goal* goal,
    void* arg)
{
    (void)uuid;
    (void)arg;
    if (goal->order < 0 || goal->order > 20) {
        return ros2ino_action::GoalResponse::REJECT;
    }
    return ros2ino_action::GoalResponse::ACCEPT_AND_EXECUTE;
}

ros2ino_action::CancelResponse handle_cancel(
    GoalHandleFibonacci* goal_handle,
    void* arg)
{
    (void)goal_handle;
    (void)arg;
    return ros2ino_action::CancelResponse::ACCEPT;
}

void handle_accepted(GoalHandleFibonacci* goal_handle, void* arg) {
    auto* state = static_cast<FibState*>(arg);
    state->handle = goal_handle;
    state->target_order = goal_handle->get_goal()->order;
    state->step = 0;
    state->last_step_ms = millis();
    state->sequence.clear();
    state->sequence.push_back(0);
    if (state->target_order > 0) {
        state->sequence.push_back(1);
        state->step = 1;
    }
}

void setup() {
    Bridge.begin();
    Serial.begin(115200);

    while (!ros2ino::available()) {
        Serial.println("No ROS2 proxy available");
        delay(1000);
    }

    static ros2ino::Node node("fibonacci_action_server");
    g_node = &node;

    auto* server = ros2ino_action::create_server<Fibonacci>(
        g_node,
        "fibonacci",
        handle_goal,
        handle_cancel,
        handle_accepted,
        &g_state
    );

    if (server == nullptr) {
        Serial.println("create_server failed");
    }
}

void loop() {
    ros2ino::spin(g_node);

    if (g_state.handle != nullptr && g_state.handle->is_active()) {
        if (g_state.handle->is_canceling()) {
            Fibonacci::Result res(g_state.sequence);
            g_state.handle->canceled(&res);
            g_state.handle = nullptr;
            Serial.println("Goal canceled");
            return;
        }

        if (millis() - g_state.last_step_ms >= 200) {
            g_state.last_step_ms = millis();

            if (g_state.step >= g_state.target_order) {
                Fibonacci::Result res(g_state.sequence);
                g_state.handle->succeed(&res);
                g_state.handle = nullptr;
                Serial.println("Goal succeeded");
                return;
            }

            size_t n = g_state.sequence.size();
            g_state.sequence.push_back(g_state.sequence[n - 1] + g_state.sequence[n - 2]);
            ++g_state.step;

            Fibonacci::Feedback fb(g_state.sequence);
            g_state.handle->publish_feedback(&fb);
        }
    }
}
