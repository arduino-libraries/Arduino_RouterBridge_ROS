/*
    This file is part of the Arduino_RouterBridge_ROS library.

    Copyright (c) Arduino s.r.l. and/or its affiliated companies

    This Source Code Form is subject to the terms of the Mozilla Public
    License, v. 2.0. If a copy of the MPL was not distributed with this
    file, You can obtain one at http://mozilla.org/MPL/2.0/.

*/

#ifndef ROUTERBRIDGE_ROS_ACTION_SERVER_H
#define ROUTERBRIDGE_ROS_ACTION_SERVER_H

#include <Arduino_RouterBridge.h>
#include <zephyr/kernel.h>
#include "common.h"
#include "action_common.h"

namespace ros2ino_action {

    class ServerInterface {
    public:
        ServerInterface() : _id(0), is_registered_(false) {}
        virtual ~ServerInterface() = default;

        virtual bool register_() = 0;
        virtual void process() = 0;

        bool isRegistered() const { return is_registered_; }
        bool hasBoundCallbacks() const { return callbacks_bound_; }

    protected:
        uint16_t _id;
        bool is_registered_;
        bool callbacks_bound_ = false;
        const char* action_name_ = nullptr;
    };

    template <typename ActionT>
    class Server;

    template <typename ActionT>
    class ServerGoalHandle {
    public:
        ServerGoalHandle() = default;

        GoalUUID get_goal_id() const { return goal_id_; }
        const typename ActionT::Goal* get_goal() const { return &goal_; }

        bool is_active() const;
        bool is_executing() const;
        bool is_canceling() const;

        void publish_feedback(const typename ActionT::Feedback* feedback);
        void succeed(const typename ActionT::Result* result);
        void canceled(const typename ActionT::Result* result);
        void abort(const typename ActionT::Result* result);

    private:
        friend class Server<ActionT>;

        void bind(Server<ActionT>* server, GoalUUID goal_id, const typename ActionT::Goal& goal) {
            server_ = server;
            goal_id_ = goal_id;
            goal_ = goal;
        }

        Server<ActionT>* server_ = nullptr;
        GoalUUID goal_id_ = 0;
        typename ActionT::Goal goal_{};
    };

    template <typename ActionT>
    class Server : public ServerInterface {
    public:
        using GoalHandle       = ServerGoalHandle<ActionT>;
        using GoalCallback     = GoalResponse(*)(const GoalUUID& uuid, const typename ActionT::Goal* goal, void* arg);
        using CancelCallback   = CancelResponse(*)(GoalHandle* goal_handle, void* arg);
        using AcceptedCallback = void(*)(GoalHandle* goal_handle, void* arg);

        Server(const char* action_name,
               GoalCallback handle_goal,
               CancelCallback handle_cancel,
               AcceptedCallback handle_accepted,
               void* callback_arg = nullptr,
               bool use_timestamps = true)
            : goal_cb_(handle_goal),
              cancel_cb_(handle_cancel),
              accepted_cb_(handle_accepted),
              callback_arg_(callback_arg),
              use_timestamps_(use_timestamps) {
            action_name_ = action_name;
            k_mutex_init(&mutex_);
        }

        bool register_() override {
            if (is_registered_) return true;

            int assigned_id = -1;
            MsgPack::str_t time_mode = use_timestamps_ ? "" : "o";
            bool rpc_ok = Bridge.call(ROS2_REGISTER_ACT_SRV_CALL,
                                      this->action_name_,
                                      ActionT::_iface,
                                      time_mode).result(assigned_id);

            if (!rpc_ok || assigned_id < 0) {
                is_registered_ = false;
                return false;
            }

            this->_id = static_cast<uint16_t>(assigned_id);
            goal_method_name_   = MsgPack::str_t("act_s/") + MsgPack::str_t(this->_id) + MsgPack::str_t("/goal");
            cancel_method_name_ = MsgPack::str_t("act_s/") + MsgPack::str_t(this->_id) + MsgPack::str_t("/cancel");

            bool goal_ok = Bridge.provide(goal_method_name_,
                [this](GoalUUID goal_id, typename ActionT::Goal goal) -> uint8_t {
                    return static_cast<uint8_t>(this->onGoal_(goal_id, goal));
                }
            );
            if (goal_ok) callbacks_bound_ = true;

            bool cancel_ok = Bridge.provide(cancel_method_name_,
                [this](GoalUUID goal_id) -> uint8_t {
                    return static_cast<uint8_t>(this->onCancel_(goal_id));
                }
            );
            if (cancel_ok) callbacks_bound_ = true;

            is_registered_ = goal_ok && cancel_ok;
            return is_registered_;
        }

        void process() override {
            if (!is_registered_) return;

            bool should_cancel_pending = false;
            bool should_accept = false;
            GoalUUID gid = 0;

            k_mutex_lock(&mutex_, K_FOREVER);
            if (state_ == GoalState::PENDING_EXECUTE) {
                gid = active_goal_id_;
                if (cancel_requested_) {
                    state_ = GoalState::IDLE;
                    active_goal_id_ = 0;
                    cancel_requested_ = false;
                    should_cancel_pending = true;
                } else {
                    state_ = GoalState::EXECUTING;
                    should_accept = true;
                }
            }
            k_mutex_unlock(&mutex_);

            if (should_cancel_pending) {
                typename ActionT::Result empty_res{};
                Bridge.notify(ROS2_ACT_SRV_RESULT_CALL,
                              this->_id,
                              gid,
                              static_cast<uint8_t>(ResultCode::CANCELED),
                              empty_res);
                return;
            }

            if (should_accept) {
                if (accepted_cb_ != nullptr) {
                    accepted_cb_(&goal_handle_, callback_arg_);
                } else {
                    typename ActionT::Result empty_res{};
                    finishGoal_(gid, ResultCode::ABORTED, empty_res);
                }
            }
        }

    private:
        friend class ServerGoalHandle<ActionT>;

        GoalResponse onGoal_(GoalUUID goal_id, const typename ActionT::Goal& goal) {
            k_mutex_lock(&mutex_, K_FOREVER);
            const bool busy = (state_ != GoalState::IDLE);
            k_mutex_unlock(&mutex_);

            if (busy) return GoalResponse::REJECT;

            GoalResponse resp = GoalResponse::REJECT;
            if (goal_cb_ != nullptr) {
                resp = goal_cb_(goal_id, &goal, callback_arg_);
            }

            if (resp == GoalResponse::ACCEPT_AND_EXECUTE || resp == GoalResponse::ACCEPT_AND_DEFER) {
                k_mutex_lock(&mutex_, K_FOREVER);
                if (state_ != GoalState::IDLE) {
                    k_mutex_unlock(&mutex_);
                    return GoalResponse::REJECT;
                }
                active_goal_id_ = goal_id;
                cancel_requested_ = false;
                goal_handle_.bind(this, goal_id, goal);
                state_ = GoalState::PENDING_EXECUTE;
                k_mutex_unlock(&mutex_);
            }

            return resp;
        }

        CancelResponse onCancel_(GoalUUID goal_id) {
            k_mutex_lock(&mutex_, K_FOREVER);
            const bool can_cancel =
                (state_ == GoalState::PENDING_EXECUTE || state_ == GoalState::EXECUTING) &&
                (active_goal_id_ == goal_id) &&
                !cancel_requested_;
            k_mutex_unlock(&mutex_);

            if (!can_cancel) return CancelResponse::REJECT;

            CancelResponse resp = (cancel_cb_ != nullptr)
                ? cancel_cb_(&goal_handle_, callback_arg_)
                : CancelResponse::ACCEPT;

            if (resp == CancelResponse::ACCEPT) {
                k_mutex_lock(&mutex_, K_FOREVER);
                if ((state_ == GoalState::PENDING_EXECUTE || state_ == GoalState::EXECUTING) &&
                    active_goal_id_ == goal_id &&
                    !cancel_requested_) {
                    cancel_requested_ = true;
                } else {
                    resp = CancelResponse::REJECT;
                }
                k_mutex_unlock(&mutex_);
            }

            return resp;
        }

        bool isGoalActive_(GoalUUID goal_id) const {
            k_mutex_lock(&mutex_, K_FOREVER);
            bool active = (state_ == GoalState::EXECUTING) && (active_goal_id_ == goal_id);
            k_mutex_unlock(&mutex_);
            return active;
        }

        bool isGoalCanceling_(GoalUUID goal_id) const {
            k_mutex_lock(&mutex_, K_FOREVER);
            bool canceling = (state_ == GoalState::EXECUTING) && (active_goal_id_ == goal_id) && cancel_requested_;
            k_mutex_unlock(&mutex_);
            return canceling;
        }

        void publishFeedback_(GoalUUID goal_id, const typename ActionT::Feedback& feedback) {
            if (!is_registered_ || !isGoalActive_(goal_id)) return;
            Bridge.notify(ROS2_ACT_SRV_FEEDBACK_CALL, this->_id, goal_id, feedback);
        }

        void finishGoal_(GoalUUID goal_id, ResultCode code, const typename ActionT::Result& result) {
            if (!is_registered_) return;

            k_mutex_lock(&mutex_, K_FOREVER);
            const bool valid = (state_ == GoalState::EXECUTING) && (active_goal_id_ == goal_id);
            if (valid) {
                state_ = GoalState::IDLE;
                active_goal_id_ = 0;
                cancel_requested_ = false;
            }
            k_mutex_unlock(&mutex_);

            if (valid) {
                Bridge.notify(ROS2_ACT_SRV_RESULT_CALL,
                              this->_id,
                              goal_id,
                              static_cast<uint8_t>(code),
                              result);
            }
        }

        GoalCallback goal_cb_ = nullptr;
        CancelCallback cancel_cb_ = nullptr;
        AcceptedCallback accepted_cb_ = nullptr;
        void* callback_arg_ = nullptr;
        bool use_timestamps_ = true;

        mutable struct k_mutex mutex_{};
        GoalState state_ = GoalState::IDLE;
        GoalUUID active_goal_id_ = 0;
        bool cancel_requested_ = false;
        GoalHandle goal_handle_{};

        MsgPack::str_t goal_method_name_;
        MsgPack::str_t cancel_method_name_;
    };

    template <typename ActionT>
    inline bool ServerGoalHandle<ActionT>::is_active() const {
        return (server_ != nullptr) && server_->isGoalActive_(goal_id_);
    }

    template <typename ActionT>
    inline bool ServerGoalHandle<ActionT>::is_executing() const {
        return is_active();
    }

    template <typename ActionT>
    inline bool ServerGoalHandle<ActionT>::is_canceling() const {
        return (server_ != nullptr) && server_->isGoalCanceling_(goal_id_);
    }

    template <typename ActionT>
    inline void ServerGoalHandle<ActionT>::publish_feedback(const typename ActionT::Feedback* feedback) {
        if (server_ == nullptr || feedback == nullptr) return;
        server_->publishFeedback_(goal_id_, *feedback);
    }

    template <typename ActionT>
    inline void ServerGoalHandle<ActionT>::succeed(const typename ActionT::Result* result) {
        if (server_ == nullptr) return;
        typename ActionT::Result empty{};
        server_->finishGoal_(goal_id_, ResultCode::SUCCEEDED, result != nullptr ? *result : empty);
    }

    template <typename ActionT>
    inline void ServerGoalHandle<ActionT>::canceled(const typename ActionT::Result* result) {
        if (server_ == nullptr) return;
        typename ActionT::Result empty{};
        server_->finishGoal_(goal_id_, ResultCode::CANCELED, result != nullptr ? *result : empty);
    }

    template <typename ActionT>
    inline void ServerGoalHandle<ActionT>::abort(const typename ActionT::Result* result) {
        if (server_ == nullptr) return;
        typename ActionT::Result empty{};
        server_->finishGoal_(goal_id_, ResultCode::ABORTED, result != nullptr ? *result : empty);
    }

} // namespace ros2ino_action

#endif // ROUTERBRIDGE_ROS_ACTION_SERVER_H
