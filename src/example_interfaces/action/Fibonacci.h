/*
    This file is part of the Arduino_RouterBridge_ROS library.

    Copyright (c) Arduino s.r.l. and/or its affiliated companies

    This Source Code Form is subject to the terms of the Mozilla Public
    License, v. 2.0. If a copy of the MPL was not distributed with this
    file, You can obtain one at http://mozilla.org/MPL/2.0/.

*/

#ifndef ROUTERBRIDGE_ROS_EXAMPLE_INTERFACES_FIBONACCI_H
#define ROUTERBRIDGE_ROS_EXAMPLE_INTERFACES_FIBONACCI_H

#include <MsgPack.h>
#include <stdint.h>
#include <vector>

#define ROUTERBRIDGE_ROS_EXAMPLE_INTERFACES_FIBONACCI "example_interfaces/action/Fibonacci"

namespace example_interfaces {
    namespace action {

        struct Fibonacci_Goal {
            MsgPack::str_t key1 = "order";
            int32_t order = 0;

            Fibonacci_Goal() = default;
            explicit Fibonacci_Goal(int32_t order) : order(order) {}

            MSGPACK_DEFINE_MAP(key1, order);

            bool operator==(const Fibonacci_Goal& other) const {
                return this->order == other.order;
            }
        };

        struct Fibonacci_Result {
            MsgPack::str_t key1 = "sequence";
            std::vector<int32_t> sequence;

            Fibonacci_Result() = default;
            explicit Fibonacci_Result(std::vector<int32_t> sequence) : sequence(std::move(sequence)) {}

            MSGPACK_DEFINE_MAP(key1, sequence);

            bool operator==(const Fibonacci_Result& other) const {
                return this->sequence == other.sequence;
            }
        };

        struct Fibonacci_Feedback {
            MsgPack::str_t key1 = "partial_sequence";
            std::vector<int32_t> partial_sequence;

            Fibonacci_Feedback() = default;
            explicit Fibonacci_Feedback(std::vector<int32_t> partial_sequence)
                : partial_sequence(std::move(partial_sequence)) {}

            MSGPACK_DEFINE_MAP(key1, partial_sequence);

            bool operator==(const Fibonacci_Feedback& other) const {
                return this->partial_sequence == other.partial_sequence;
            }
        };

        struct Fibonacci {
            static constexpr const char* _iface = ROUTERBRIDGE_ROS_EXAMPLE_INTERFACES_FIBONACCI;

            using Goal = Fibonacci_Goal;
            using Result = Fibonacci_Result;
            using Feedback = Fibonacci_Feedback;
        };

    } // namespace action
} // namespace example_interfaces

#endif // ROUTERBRIDGE_ROS_EXAMPLE_INTERFACES_FIBONACCI_H
