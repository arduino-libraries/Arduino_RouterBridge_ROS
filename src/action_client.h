/*
    This file is part of the Arduino_RouterBridge_ROS library.

    Copyright (c) Arduino s.r.l. and/or its affiliated companies

    This Source Code Form is subject to the terms of the Mozilla Public
    License, v. 2.0. If a copy of the MPL was not distributed with this
    file, You can obtain one at http://mozilla.org/MPL/2.0/.

*/

#ifndef ROUTERBRIDGE_ROS_ACTION_CLIENT_H
#define ROUTERBRIDGE_ROS_ACTION_CLIENT_H

#include <Arduino_RouterBridge.h>
#include <zephyr/kernel.h>
#include "common.h"
#include "action_common.h"

#ifndef ROUTERBRIDGE_ROS_ACT_CLI_MAX_GOALS
#define ROUTERBRIDGE_ROS_ACT_CLI_MAX_GOALS 2
#endif

#ifndef ROUTERBRIDGE_ROS_ACT_CLI_QUEUE_SIZE
#define ROUTERBRIDGE_ROS_ACT_CLI_QUEUE_SIZE 8
#endif
static_assert(ROUTERBRIDGE_ROS_ACT_CLI_QUEUE_SIZE >= 3,
              "ROUTERBRIDGE_ROS_ACT_CLI_QUEUE_SIZE must be at least 3");

namespace ros2ino_action {

    class ClientInterface {
    public:
        ClientInterface() : _id(0), is_registered_(false) {}
        virtual ~ClientInterface() = default;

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
    class Client;

    template <typename ActionT>
    class ClientGoalHandle {
    public:
        struct WrappedResult {
            GoalUUID goal_id = 0;
            ResultCode code = ResultCode::UNKNOWN;
            typename ActionT::Result result{};
        };

        ClientGoalHandle() = default;

        GoalUUID get_goal_id() const { return goal_id_; }
        bool is_accepted() const { return accepted_; }

    private:
        friend class Client<ActionT>;

        void bind(GoalUUID goal_id, bool accepted) {
            goal_id_ = goal_id;
            accepted_ = accepted;
        }

        GoalUUID goal_id_ = 0;
        bool accepted_ = false;
    };

    template <typename ActionT>
    class Client : public ClientInterface {
    public:
        using GoalHandle    = ClientGoalHandle<ActionT>;
        using WrappedResult = typename GoalHandle::WrappedResult;

        using GoalResponseCallback = void(*)(GoalHandle* goal_handle, void* arg);
        using FeedbackCallback     = void(*)(GoalHandle* goal_handle, const typename ActionT::Feedback* feedback, void* arg);
        using ResultCallback       = void(*)(const WrappedResult* result, void* arg);

        struct SendGoalOptions {
            GoalResponseCallback goal_response_callback = nullptr;
            FeedbackCallback feedback_callback = nullptr;
            ResultCallback result_callback = nullptr;
            void* callback_arg = nullptr;
        };

        explicit Client(const char* action_name, bool use_timestamps = true)
            : use_timestamps_(use_timestamps) {
            action_name_ = action_name;
            k_mutex_init(&mutex_);
        }

        bool register_() override {
            if (is_registered_) return true;

            int assigned_id = -1;
            MsgPack::str_t time_mode = use_timestamps_ ? "" : "o";
            bool rpc_ok = Bridge.call(ROS2_REGISTER_ACT_CLI_CALL,
                                      this->action_name_,
                                      ActionT::_iface,
                                      time_mode).result(assigned_id);

            if (!rpc_ok || assigned_id < 0) {
                is_registered_ = false;
                return false;
            }

            this->_id = static_cast<uint16_t>(assigned_id);
            goal_resp_method_name_ = MsgPack::str_t("act_c/") + MsgPack::str_t(this->_id) + MsgPack::str_t("/goal_resp");
            feedback_method_name_  = MsgPack::str_t("act_c/") + MsgPack::str_t(this->_id) + MsgPack::str_t("/feedback");
            result_method_name_    = MsgPack::str_t("act_c/") + MsgPack::str_t(this->_id) + MsgPack::str_t("/result");

            bool gr_ok = Bridge.provide(goal_resp_method_name_,
                [this](GoalUUID goal_id, bool accepted) -> void {
                    this->enqueueGoalResponse_(goal_id, accepted);
                }
            );
            if (gr_ok) callbacks_bound_ = true;

            bool fb_ok = Bridge.provide(feedback_method_name_,
                [this](GoalUUID goal_id, typename ActionT::Feedback feedback) -> void {
                    this->enqueueFeedback_(goal_id, feedback);
                }
            );
            if (fb_ok) callbacks_bound_ = true;

            bool res_ok = Bridge.provide(result_method_name_,
                [this](GoalUUID goal_id, uint8_t code, typename ActionT::Result result) -> void {
                    this->enqueueResult_(goal_id, static_cast<ResultCode>(code), result);
                }
            );
            if (res_ok) callbacks_bound_ = true;

            is_registered_ = gr_ok && fb_ok && res_ok;
            return is_registered_;
        }

        bool async_send_goal(const typename ActionT::Goal* goal,
                             const SendGoalOptions& options = SendGoalOptions{},
                             GoalUUID* out_goal_id = nullptr) {
            if (!is_registered_ || goal == nullptr) return false;

            GoalUUID gid = 0;
            k_mutex_lock(&mutex_, K_FOREVER);
            int idx = findFreeSlotLocked_();
            if (idx < 0) {
                k_mutex_unlock(&mutex_);
                return false;
            }
            gid = ++next_goal_id_;
            if (gid == 0) gid = ++next_goal_id_;

            slots_[idx].active = true;
            slots_[idx].accepted = false;
            slots_[idx].goal_id = gid;
            slots_[idx].options = options;
            slots_[idx].handle.bind(gid, false);
            k_mutex_unlock(&mutex_);

            bool dispatched = false;
            bool rpc_ok = Bridge.call(ROS2_ACT_CLI_SEND_GOAL_CALL,
                                      this->_id,
                                      gid,
                                      *goal).result(dispatched);

            if (!rpc_ok || !dispatched) {
                k_mutex_lock(&mutex_, K_FOREVER);
                clearSlotLocked_(gid);
                k_mutex_unlock(&mutex_);
                return false;
            }

            if (out_goal_id != nullptr) {
                *out_goal_id = gid;
            }
            return true;
        }

        CancelResponse async_cancel_goal(GoalUUID goal_id) {
            if (!is_registered_ || goal_id == 0) return CancelResponse::REJECT;

            uint8_t resp = static_cast<uint8_t>(CancelResponse::REJECT);
            bool ok = Bridge.call(ROS2_ACT_CLI_CANCEL_CALL, this->_id, goal_id).result(resp);
            return ok ? static_cast<CancelResponse>(resp) : CancelResponse::REJECT;
        }

        CancelResponse async_cancel_goal(const GoalHandle* goal_handle) {
            if (goal_handle == nullptr) return CancelResponse::REJECT;
            return async_cancel_goal(goal_handle->get_goal_id());
        }

        void process() override {
            if (!is_registered_) return;

            while (true) {
                Event ev{};
                k_mutex_lock(&mutex_, K_FOREVER);
                if (q_count_ == 0) {
                    k_mutex_unlock(&mutex_);
                    break;
                }
                ev = queue_[q_head_];
                queue_[q_head_] = Event{};
                q_head_ = (q_head_ + 1) % ROUTERBRIDGE_ROS_ACT_CLI_QUEUE_SIZE;
                --q_count_;
                k_mutex_unlock(&mutex_);

                dispatchEvent_(ev);
            }
        }

    private:
        enum class EventType : uint8_t {
            NONE = 0,
            GOAL_RESPONSE = 1,
            FEEDBACK = 2,
            RESULT = 3,
        };

        struct Event {
            EventType type = EventType::NONE;
            GoalUUID goal_id = 0;
            bool accepted = false;
            ResultCode code = ResultCode::UNKNOWN;
            typename ActionT::Feedback feedback{};
            typename ActionT::Result result{};
        };

        struct GoalSlot {
            bool active = false;
            bool accepted = false;
            GoalUUID goal_id = 0;
            SendGoalOptions options{};
            GoalHandle handle{};
        };

        int findFreeSlotLocked_() const {
            for (int i = 0; i < ROUTERBRIDGE_ROS_ACT_CLI_MAX_GOALS; ++i) {
                if (!slots_[i].active) return i;
            }
            return -1;
        }

        int findSlotLocked_(GoalUUID goal_id) const {
            for (int i = 0; i < ROUTERBRIDGE_ROS_ACT_CLI_MAX_GOALS; ++i) {
                if (slots_[i].active && slots_[i].goal_id == goal_id) return i;
            }
            return -1;
        }

        void clearSlotLocked_(GoalUUID goal_id) {
            int idx = findSlotLocked_(goal_id);
            if (idx >= 0) slots_[idx] = GoalSlot{};
        }

        void enqueueGoalResponse_(GoalUUID goal_id, bool accepted) {
            k_mutex_lock(&mutex_, K_FOREVER);
            if (q_count_ < ROUTERBRIDGE_ROS_ACT_CLI_QUEUE_SIZE) {
                Event& ev = queue_[q_tail_];
                ev.type = EventType::GOAL_RESPONSE;
                ev.goal_id = goal_id;
                ev.accepted = accepted;
                q_tail_ = (q_tail_ + 1) % ROUTERBRIDGE_ROS_ACT_CLI_QUEUE_SIZE;
                ++q_count_;
            }
            k_mutex_unlock(&mutex_);
        }

        void enqueueFeedback_(GoalUUID goal_id, const typename ActionT::Feedback& feedback) {
            k_mutex_lock(&mutex_, K_FOREVER);
            if (q_count_ < (ROUTERBRIDGE_ROS_ACT_CLI_QUEUE_SIZE - 2)) {
                Event& ev = queue_[q_tail_];
                ev.type = EventType::FEEDBACK;
                ev.goal_id = goal_id;
                ev.feedback = feedback;
                q_tail_ = (q_tail_ + 1) % ROUTERBRIDGE_ROS_ACT_CLI_QUEUE_SIZE;
                ++q_count_;
            }
            k_mutex_unlock(&mutex_);
        }

        void enqueueResult_(GoalUUID goal_id, ResultCode code, const typename ActionT::Result& result) {
            k_mutex_lock(&mutex_, K_FOREVER);
            if (q_count_ < ROUTERBRIDGE_ROS_ACT_CLI_QUEUE_SIZE) {
                Event& ev = queue_[q_tail_];
                ev.type = EventType::RESULT;
                ev.goal_id = goal_id;
                ev.code = code;
                ev.result = result;
                q_tail_ = (q_tail_ + 1) % ROUTERBRIDGE_ROS_ACT_CLI_QUEUE_SIZE;
                ++q_count_;
            }
            k_mutex_unlock(&mutex_);
        }

        void dispatchEvent_(const Event& ev) {
            if (ev.type == EventType::GOAL_RESPONSE) {
                GoalResponseCallback cb = nullptr;
                void* arg = nullptr;
                GoalHandle handle_copy{};
                GoalHandle* handle_ptr = nullptr;

                k_mutex_lock(&mutex_, K_FOREVER);
                int idx = findSlotLocked_(ev.goal_id);
                if (idx >= 0) {
                    cb = slots_[idx].options.goal_response_callback;
                    arg = slots_[idx].options.callback_arg;
                    if (ev.accepted) {
                        slots_[idx].accepted = true;
                        slots_[idx].handle.bind(ev.goal_id, true);
                        handle_copy = slots_[idx].handle;
                        handle_ptr = &handle_copy;
                    } else {
                        slots_[idx] = GoalSlot{};
                    }
                }
                k_mutex_unlock(&mutex_);

                if (cb != nullptr) cb(handle_ptr, arg);
            } else if (ev.type == EventType::FEEDBACK) {
                FeedbackCallback cb = nullptr;
                void* arg = nullptr;
                GoalHandle handle_copy{};

                k_mutex_lock(&mutex_, K_FOREVER);
                int idx = findSlotLocked_(ev.goal_id);
                if (idx >= 0 && slots_[idx].accepted) {
                    cb = slots_[idx].options.feedback_callback;
                    arg = slots_[idx].options.callback_arg;
                    handle_copy = slots_[idx].handle;
                }
                k_mutex_unlock(&mutex_);

                if (cb != nullptr) cb(&handle_copy, &ev.feedback, arg);
            } else if (ev.type == EventType::RESULT) {
                ResultCallback cb = nullptr;
                void* arg = nullptr;

                k_mutex_lock(&mutex_, K_FOREVER);
                int idx = findSlotLocked_(ev.goal_id);
                if (idx >= 0) {
                    cb = slots_[idx].options.result_callback;
                    arg = slots_[idx].options.callback_arg;
                    slots_[idx] = GoalSlot{};
                }
                k_mutex_unlock(&mutex_);

                if (cb != nullptr) {
                    WrappedResult wrapped{};
                    wrapped.goal_id = ev.goal_id;
                    wrapped.code = ev.code;
                    wrapped.result = ev.result;
                    cb(&wrapped, arg);
                }
            }
        }

        bool use_timestamps_ = true;

        struct k_mutex mutex_{};
        GoalUUID next_goal_id_ = 0;
        GoalSlot slots_[ROUTERBRIDGE_ROS_ACT_CLI_MAX_GOALS]{};

        Event queue_[ROUTERBRIDGE_ROS_ACT_CLI_QUEUE_SIZE]{};
        size_t q_head_ = 0;
        size_t q_tail_ = 0;
        size_t q_count_ = 0;

        MsgPack::str_t goal_resp_method_name_;
        MsgPack::str_t feedback_method_name_;
        MsgPack::str_t result_method_name_;
    };

} // namespace ros2ino_action

#endif // ROUTERBRIDGE_ROS_ACTION_CLIENT_H
