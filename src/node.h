/*
    This file is part of the Arduino_RouterBridge_ROS library.

    Copyright (c) Arduino s.r.l. and/or its affiliated companies

    This Source Code Form is subject to the terms of the Mozilla Public
    License, v. 2.0. If a copy of the MPL was not distributed with this
    file, You can obtain one at http://mozilla.org/MPL/2.0/.

*/

#ifndef ROUTERBRIDGE_ROS_NODE_H
#define ROUTERBRIDGE_ROS_NODE_H

#define ROS2_TIME_CALL "ros2/time"
#define RTC_UPDATE_T 10000

#include <zephyr/drivers/rtc.h>
#include <time.h>
#include "publisher.h"
#include "subscriber.h"
#include "service.h"
#include "client.h"
#include "action_server.h"
#include "action_client.h"
#include "builtin_interfaces/Time.h"

namespace ros2ino { class Node; }

namespace ros2ino_action {
    template <typename ActionT>
    Server<ActionT>* create_server(
        ros2ino::Node* node,
        const char* name,
        typename Server<ActionT>::GoalCallback handle_goal,
        typename Server<ActionT>::CancelCallback handle_cancel,
        typename Server<ActionT>::AcceptedCallback handle_accepted,
        void* callback_arg = nullptr,
        bool use_timestamps = true);

    template <typename ActionT>
    Client<ActionT>* create_client(
        ros2ino::Node* node,
        const char* name,
        bool use_timestamps = true);
}

namespace ros2ino {

class Node {

    const char* name_;
    const char* node_namespace_;

public:
    explicit Node(const char* name, const char* node_namespace = "/"): name_(name), node_namespace_(node_namespace)
    {
        ros2ino::reset();
    }

    template <typename SrvType>
    Service<SrvType>* create_service(const char* service_name, ServiceCallback callback, void* callback_arg, bool use_service_timestamps=true) {

        for (int i=0; i<ROUTERBRIDGE_ROS_SRV_MAX; i++)
        {
            if (srv_list[i] == nullptr)
            {
                auto* srv_ptr = new Service<SrvType>(service_name, callback, callback_arg, use_service_timestamps);
                if (!srv_ptr->isRegistered()) {delete srv_ptr; return nullptr;}
                srv_list[i] = srv_ptr;
                return (Service<SrvType>*)srv_list[i];
            }
        }

        return nullptr;
    }

    template <typename SrvType>
    Client<SrvType>* create_client(const char* service_name)
    {
        for (int i=0; i<ROUTERBRIDGE_ROS_SRV_CLI_MAX; i++)
        {
            if (cli_list[i] == nullptr)
            {
                auto* cli_ptr = new Client<SrvType>(service_name);
                if (!cli_ptr->isRegistered()) {delete cli_ptr; return nullptr;}
                cli_list[i] = cli_ptr;
                return (Client<SrvType>*)cli_list[i];
            }
        }

        return nullptr;
    }

    template <typename MsgType>
    Publisher<MsgType>* create_publisher(const char* topic_name, const QoS* qos_profile=nullptr, bool use_publisher_timestamps=true) {

        for (int i=0; i<ROUTERBRIDGE_ROS_PUB_MAX; ++i)
        {
            if (pub_list[i] == nullptr)
            {
                auto* pub_ptr = new Publisher<MsgType>(topic_name, qos_profile, use_publisher_timestamps);
                if (!pub_ptr->isRegistered()) {delete pub_ptr; return nullptr;}
                pub_list[i] = pub_ptr;
                return (Publisher<MsgType>*)pub_list[i];
            }
        }

        return nullptr;
    }

    // TODO
    // deletePublisher(const char* topic_name) {}
    // deletePublisher(uint16_t id_) {}

    template <typename MsgType>
    Subscriber<MsgType>* create_subscription(const char* topic_name, CallBack callback, void* callback_arg) {

        for (int i=0; i<ROUTERBRIDGE_ROS_SUB_MAX; ++i)
        {
            if (sub_list[i] == nullptr)
            {
                auto* sub_ptr = new Subscriber<MsgType>(topic_name, callback, callback_arg);
                if (!sub_ptr->isSubscribed()) {delete sub_ptr; return nullptr;}
                sub_list[i] = sub_ptr;
                return (Subscriber<MsgType>*)sub_list[i];
            }
        }

        return nullptr;
    }

    // TODO
    // deleteSubscription(const char* topic_name) {}
    // deleteSubscription(uint16_t id_) {}

    static builtin_interfaces::msg::Time now()
    {
        builtin_interfaces::msg::Time time{};
        const struct device *rtc_dev = DEVICE_DT_GET(DT_NODELABEL(rtc));

        // Fallback to system milliseconds if the RTC device is not available
        if (!device_is_ready(rtc_dev)) {
            uint32_t ms = millis();
            time.sec = ms / 1000;
            time.nanosec = (ms % 1000) * 1000000U;
            return time;
        }

        // Periodically update RTC with time from the ROS2 bridge
        static uint32_t last_rtc_update = 0;
        uint32_t current_ms = millis();

        if (current_ms - last_rtc_update > RTC_UPDATE_T) {
            last_rtc_update = current_ms;

            MsgPack::object::timespec time_spec;
            Bridge.call(ROS2_TIME_CALL).result(time_spec);

            struct tm* temp_tm = nullptr;
            struct rtc_time rtc_tm = {};

            // Convert Unix timestamp to broken-down time
            auto timestamp = (time_t)time_spec.tv_sec;
            temp_tm = gmtime(&timestamp);
            if (temp_tm == nullptr) {
                // Fallback on conversion failure
                uint32_t ms = millis();
                time.sec = ms / 1000;
                time.nanosec = (ms % 1000) * 1000000U;
                return time;
            }

            // Copy time components to RTC structure
            rtc_tm.tm_sec  = temp_tm->tm_sec;
            rtc_tm.tm_min  = temp_tm->tm_min;
            rtc_tm.tm_hour = temp_tm->tm_hour;
            rtc_tm.tm_mday = temp_tm->tm_mday;
            rtc_tm.tm_mon  = temp_tm->tm_mon;
            rtc_tm.tm_year = temp_tm->tm_year;
            rtc_tm.tm_wday = temp_tm->tm_wday;
            rtc_tm.tm_yday = temp_tm->tm_yday;
            rtc_tm.tm_isdst = 0;
            rtc_tm.tm_nsec = time_spec.tv_nsec;

            // Update RTC hardware
            if (rtc_set_time(rtc_dev, &rtc_tm) != 0) {
                // Fallback to milliseconds on RTC write failure
                uint32_t ms = millis();
                time.sec = ms / 1000;
                time.nanosec = (ms % 1000) * 1000000U;
                return time;
            }
        }

        // Read current time from RTC
        struct rtc_time z_time = {};
        int rc = rtc_get_time(rtc_dev, &z_time);

        if (rc == 0) {
            struct tm* z_tm = rtc_time_to_tm(&z_time);
            if (z_tm != nullptr) {
                time.sec = (int32_t)mktime(z_tm);
                time.nanosec = z_time.tm_nsec;
            } else {
                // Fallback on conversion failure
                uint32_t ms = millis();
                time.sec = ms / 1000;
                time.nanosec = (ms % 1000) * 1000000U;
            }
        } else {
            // Fallback to milliseconds on RTC read failure
            uint32_t ms = millis();
            time.sec = ms / 1000;
            time.nanosec = (ms % 1000) * 1000000U;
        }

        return time;
    }

    static void create_wall_timer(uint32_t msec, CallBack callback, void* callback_arg, PublisherInterface* pub) {
        if(pub == nullptr) return;

        pub->setPublishInterval(msec);
        pub->registerCallback(callback, callback_arg);
    }

    void runPublishers() {

        for (int i=0; i<ROUTERBRIDGE_ROS_PUB_MAX; ++i)
        {
            if (pub_list[i] != nullptr && pub_list[i]->isTimeToPublish())
            {
                pub_list[i]->publish();
            }
        }

    }

    void runActions() {

        for (int i = 0; i < ROUTERBRIDGE_ROS_ACT_SRV_MAX; ++i)
        {
            if (act_srv_list[i] != nullptr)
            {
                act_srv_list[i]->process();
            }
        }

        for (int i = 0; i < ROUTERBRIDGE_ROS_ACT_CLI_MAX; ++i)
        {
            if (act_cli_list[i] != nullptr)
            {
                act_cli_list[i]->process();
            }
        }

    }

private:
    template <typename ActionT>
    friend ros2ino_action::Server<ActionT>* ros2ino_action::create_server(
        Node*,
        const char*,
        typename ros2ino_action::Server<ActionT>::GoalCallback,
        typename ros2ino_action::Server<ActionT>::CancelCallback,
        typename ros2ino_action::Server<ActionT>::AcceptedCallback,
        void*,
        bool);

    template <typename ActionT>
    friend ros2ino_action::Client<ActionT>* ros2ino_action::create_client(
        Node*,
        const char*,
        bool);

    PublisherInterface* pub_list[ROUTERBRIDGE_ROS_PUB_MAX]{};
    SubscriberInterface* sub_list[ROUTERBRIDGE_ROS_SUB_MAX]{};
    ServiceInterface* srv_list[ROUTERBRIDGE_ROS_SRV_MAX]{};
    ClientInterface* cli_list[ROUTERBRIDGE_ROS_SRV_CLI_MAX]{};
    ros2ino_action::ServerInterface* act_srv_list[ROUTERBRIDGE_ROS_ACT_SRV_MAX]{};
    ros2ino_action::ClientInterface* act_cli_list[ROUTERBRIDGE_ROS_ACT_CLI_MAX]{};
};

inline void spin(Node* node) {
    if (node == nullptr) return;
    node->runPublishers();
    node->runActions();
}

}

namespace ros2ino_action {

    template <typename ActionT>
    Server<ActionT>* create_server(
        ros2ino::Node* node,
        const char* name,
        typename Server<ActionT>::GoalCallback handle_goal,
        typename Server<ActionT>::CancelCallback handle_cancel,
        typename Server<ActionT>::AcceptedCallback handle_accepted,
        void* callback_arg,
        bool use_timestamps)
    {
        if (node == nullptr) return nullptr;

        for (int i = 0; i < ROUTERBRIDGE_ROS_ACT_SRV_MAX; ++i) {
            if (node->act_srv_list[i] == nullptr) {
                auto* srv_ptr = new Server<ActionT>(
                    name, handle_goal, handle_cancel, handle_accepted, callback_arg, use_timestamps);
                if (!srv_ptr->register_()) {
                    if (!srv_ptr->hasBoundCallbacks()) delete srv_ptr;
                    return nullptr;
                }
                node->act_srv_list[i] = srv_ptr;
                return srv_ptr;
            }
        }

        return nullptr;
    }

    template <typename ActionT>
    Client<ActionT>* create_client(
        ros2ino::Node* node,
        const char* name,
        bool use_timestamps)
    {
        if (node == nullptr) return nullptr;

        for (int i = 0; i < ROUTERBRIDGE_ROS_ACT_CLI_MAX; ++i) {
            if (node->act_cli_list[i] == nullptr) {
                auto* cli_ptr = new Client<ActionT>(name, use_timestamps);
                if (!cli_ptr->register_()) {
                    if (!cli_ptr->hasBoundCallbacks()) delete cli_ptr;
                    return nullptr;
                }
                node->act_cli_list[i] = cli_ptr;
                return cli_ptr;
            }
        }

        return nullptr;
    }

} // namespace ros2ino_action

#endif //ROUTERBRIDGE_ROS_NODE_H
