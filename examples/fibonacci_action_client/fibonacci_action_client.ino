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
using GoalHandleFibonacci = ros2ino_action::ClientGoalHandle<Fibonacci>;

ros2ino::Node* g_node = nullptr;
ros2ino_action::Client<Fibonacci>* g_client = nullptr;
bool g_goal_in_flight = false;

void goal_response_callback(GoalHandleFibonacci* goal_handle, void* arg) {
    (void)arg;
    if (goal_handle == nullptr) {
        Serial.println("Goal was rejected by server");
        g_goal_in_flight = false;
        return;
    }
    Serial.print("Goal accepted with id: ");
    Serial.println(goal_handle->get_goal_id());
}

void feedback_callback(
    GoalHandleFibonacci* goal_handle,
    const Fibonacci::Feedback* feedback,
    void* arg)
{
    (void)goal_handle;
    (void)arg;
    Serial.print("Feedback:");
    for (int32_t v : feedback->partial_sequence) {
        Serial.print(" ");
        Serial.print(v);
    }
    Serial.println();
}

void result_callback(const GoalHandleFibonacci::WrappedResult* wrapped, void* arg) {
    (void)arg;
    Serial.print("Result code ");
    Serial.print(static_cast<int>(wrapped->code));
    Serial.print(":");
    for (int32_t v : wrapped->result.sequence) {
        Serial.print(" ");
        Serial.print(v);
    }
    Serial.println();
    g_goal_in_flight = false;
}

void setup() {
    Bridge.begin();
    Serial.begin(115200);

    while (!ros2ino::available()) {
        Serial.println("No ROS2 proxy available");
        delay(1000);
    }

    static ros2ino::Node node("fibonacci_action_client");
    g_node = &node;

    g_client = ros2ino_action::create_client<Fibonacci>(g_node, "fibonacci");
    if (g_client == nullptr) {
        Serial.println("create_client failed");
    }
}

void loop() {
    ros2ino::spin(g_node);

    static unsigned long last_send_ms = 0;
    if (g_client != nullptr && !g_goal_in_flight && (millis() - last_send_ms > 5000)) {
        last_send_ms = millis();

        Fibonacci::Goal goal(10);
        ros2ino_action::Client<Fibonacci>::SendGoalOptions send_goal_options;
        send_goal_options.goal_response_callback = goal_response_callback;
        send_goal_options.feedback_callback = feedback_callback;
        send_goal_options.result_callback = result_callback;

        if (g_client->async_send_goal(&goal, send_goal_options)) {
            g_goal_in_flight = true;
            Serial.println("Goal dispatched");
        } else {
            Serial.println("Failed to dispatch goal");
        }
    }
}
