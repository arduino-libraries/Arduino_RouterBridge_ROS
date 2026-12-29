/*
    This file is part of the Arduino_RouterBridge_ROS library.

    Copyright (c) Arduino s.r.l. and/or its affiliated companies

    This Source Code Form is subject to the terms of the Mozilla Public
    License, v. 2.0. If a copy of the MPL was not distributed with this
    file, You can obtain one at http://mozilla.org/MPL/2.0/.

*/

#ifndef ROUTERBRIDGE_ROS_ACTION_COMMON_H
#define ROUTERBRIDGE_ROS_ACTION_COMMON_H

#include <stdint.h>

#define ROS2_REGISTER_ACT_SRV_CALL  "ros2/act_srv_reg"
#define ROS2_ACT_SRV_FEEDBACK_CALL  "ros2/act_srv_feedback"
#define ROS2_ACT_SRV_RESULT_CALL    "ros2/act_srv_result"

#define ROS2_REGISTER_ACT_CLI_CALL  "ros2/act_cli_reg"
#define ROS2_ACT_CLI_SEND_GOAL_CALL "ros2/act_cli_send_goal"
#define ROS2_ACT_CLI_CANCEL_CALL    "ros2/act_cli_cancel"

namespace ros2ino_action {

    using GoalUUID = uint32_t;

    enum class GoalResponse : uint8_t {
        REJECT = 1,
        ACCEPT_AND_EXECUTE = 2,
        ACCEPT_AND_DEFER = 3,
    };

    enum class CancelResponse : uint8_t {
        REJECT = 1,
        ACCEPT = 2,
    };

    enum class ResultCode : uint8_t {
        UNKNOWN = 0,
        SUCCEEDED = 4,
        CANCELED = 5,
        ABORTED = 6,
    };

    enum class GoalState : uint8_t {
        IDLE = 0,
        PENDING_EXECUTE = 1,
        EXECUTING = 2,
    };

} // namespace ros2ino_action

#endif // ROUTERBRIDGE_ROS_ACTION_COMMON_H
