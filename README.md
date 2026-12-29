# ⚠️ Arduino_RouterBridge_ROS
> 🚧 **WORK IN PROGRESS (WIP)**

Arduino library to interface to ROS 2 through Arduino Router

---

## 🤖 Architecture Overview
> ⚠️ COMPATIBILITY: At the moment the [**Arduino® VENTUNO Q™**](https://www.arduino.cc/product-ventuno-q) is the only board supported
* **MCU side (Arduino):** Runs firmware built with this standalone Arduino library.
* **MPU side (Linux):** Runs the `arduino_proxy` node in [arduino_router_ros](https://github.com/arduino/arduino_router_ros) to expose MCU RPC interfaces as ROS 2 topics and services.

---

## ✅ Prerequisites

ROS 2 Jazzy must be installed and sourced on the Linux side  
The library is based on [Arduino_RouterBridge](https://github.com/arduino-libraries/Arduino_RouterBridge.git) so an instance of arduino-router.service must be running  
An arduino_proxy ROS 2 node must be running via the following command

```bash
ros2 run arduino_router_ros arduino_proxy
```

---

## Actions API (`ros2ino_action`)

Actions mirror the official `rclcpp_action` API under the `ros2ino_action` namespace, adapted to MCU-friendly C++ types (`const char*`, raw pointers, function pointers with `void* arg`, and `GoalUUID = uint32_t` mapped to ROS 2 UUIDs by `arduino_proxy`).

> **Note:** Proxy-side action support in `arduino_router_ros` is planned next and not yet required to compile MCU sketches.

### Mapping from `rclcpp_action`

| `rclcpp_action` | `ros2ino_action` |
| :--- | :--- |
| `rclcpp_action::Server<ActionT>` | `ros2ino_action::Server<ActionT>` |
| `rclcpp_action::Client<ActionT>` | `ros2ino_action::Client<ActionT>` |
| `rclcpp_action::ServerGoalHandle<ActionT>` | `ros2ino_action::ServerGoalHandle<ActionT>` |
| `rclcpp_action::ClientGoalHandle<ActionT>` | `ros2ino_action::ClientGoalHandle<ActionT>` |
| `rclcpp_action::create_server<ActionT>(...)` | `ros2ino_action::create_server<ActionT>(node, name, handle_goal, handle_cancel, handle_accepted, callback_arg = nullptr, use_timestamps = true)` |
| `rclcpp_action::create_client<ActionT>(...)` | `ros2ino_action::create_client<ActionT>(node, name, use_timestamps = true)` |
| `GoalResponse` / `CancelResponse` / `ResultCode` | Same names and values (`ResultCode` matches `action_msgs::msg::GoalStatus`) |

### Action Server

- `ros2ino_action::create_server<ActionT>(...)` registers the server with the proxy and attaches it to `node`.
- Callback signatures:
  - `GoalResponse handle_goal(const GoalUUID& uuid, const ActionT::Goal* goal, void* arg)`
  - `CancelResponse handle_cancel(ServerGoalHandle<ActionT>* goal_handle, void* arg)`
  - `void handle_accepted(ServerGoalHandle<ActionT>* goal_handle, void* arg)`
- `ServerGoalHandle<ActionT>` methods: `get_goal_id()`, `get_goal()`, `is_active()`, `is_executing()`, `is_canceling()`, `publish_feedback(fb)`, `succeed(res)`, `canceled(res)`, `abort(res)`.
- Only **1 active goal per server** is allowed; concurrent goals are automatically rejected.
- If a cancel arrives while a goal is queued (`PENDING_EXECUTE`) before `handle_accepted` runs, the next `ros2ino::spin()` transitions directly to `CANCELED` and notifies the proxy without invoking `handle_accepted`.
- Feedback and terminal results are sent via `Bridge.notify()` (retries, if needed, are handled on the proxy side).

### Action Client

- `ros2ino_action::create_client<ActionT>(node, name, use_timestamps = true)` registers the client with the proxy and attaches it to `node`.
- `async_send_goal(const ActionT::Goal* goal, const SendGoalOptions& options = {}, GoalUUID* out_goal_id = nullptr)` allocates a client-side `GoalUUID` before calling the proxy to avoid racing incoming responses, and returns `true` if dispatched.
- `SendGoalOptions` fields:
  - `goal_response_callback(ClientGoalHandle<ActionT>* goal_handle, void* arg)` (`nullptr` when rejected)
  - `feedback_callback(ClientGoalHandle<ActionT>* goal_handle, const ActionT::Feedback* feedback, void* arg)`
  - `result_callback(const ClientGoalHandle<ActionT>::WrappedResult* result, void* arg)`
  - `callback_arg`
- `async_cancel_goal(goal_handle)` / `async_cancel_goal(goal_id)` returns `CancelResponse`.

### Execution & Threading Model

`Arduino_RouterBridge` runs incoming RPC callbacks on a single Zephyr thread (`bridge`), so long-running work must never block inside `Bridge.provide` handlers:

- `Server::handle_goal` and `Server::handle_cancel` run synchronously on the `bridge` thread and **must stay short and non-blocking**.
- `Server::handle_accepted` and all `Client` callbacks (`goal_response_callback`, `feedback_callback`, `result_callback`) run on the main thread inside `ros2ino::spin(node)`.
- Drive goal execution cooperatively inside `loop()` (see `examples/fibonacci_action_server/fibonacci_action_server.ino` and `examples/fibonacci_action_client/fibonacci_action_client.ino`).

### Configuration Limits

| Macro | Default | Purpose |
| :--- | :--- | :--- |
| `ROUTERBRIDGE_ROS_ACT_SRV_MAX` | `4` | Max action servers per `Node` |
| `ROUTERBRIDGE_ROS_ACT_CLI_MAX` | `4` | Max action clients per `Node` |
| `ROUTERBRIDGE_ROS_ACT_CLI_MAX_GOALS` | `2` | Max concurrent tracked goals per `Client` |
| `ROUTERBRIDGE_ROS_ACT_CLI_QUEUE_SIZE` | `8` | Ordered event queue size per `Client` (minimum `3`; last 2 slots reserved for goal response and result) |

> **Buffer caveat:** `Arduino_RPClite` defaults to a 256-byte RPC buffer, so keep vector/array payloads (e.g. `Fibonacci::Goal::order`) compact unless you raise the buffer size.

### RouterBridge Wire Protocol (for `arduino_router_ros`)

| Role | Direction | Method | Mode | Payload → Return |
| :--- | :--- | :--- | :--- | :--- |
| Server | MCU → Proxy | `ros2/act_srv_reg` | `call` | `(action_name, iface, time_mode)` → `id: int` |
| Server | Proxy → MCU | `act_s/<id>/goal` | `call` | `(goal_id: u32, goal)` → `GoalResponse: u8` |
| Server | Proxy → MCU | `act_s/<id>/cancel` | `call` | `(goal_id: u32)` → `CancelResponse: u8` |
| Server | MCU → Proxy | `ros2/act_srv_feedback` | `notify` | `(id, goal_id: u32, feedback)` |
| Server | MCU → Proxy | `ros2/act_srv_result` | `notify` | `(id, goal_id: u32, code: u8, result)` |
| Client | MCU → Proxy | `ros2/act_cli_reg` | `call` | `(action_name, iface, time_mode)` → `id: int` |
| Client | MCU → Proxy | `ros2/act_cli_send_goal` | `call` | `(id, goal_id: u32, goal)` → `dispatched: bool` |
| Client | Proxy → MCU | `act_c/<id>/goal_resp` | `notify` | `(goal_id: u32, accepted: bool)` |
| Client | Proxy → MCU | `act_c/<id>/feedback` | `notify` | `(goal_id: u32, feedback)` |
| Client | Proxy → MCU | `act_c/<id>/result` | `notify` | `(goal_id: u32, code: u8, result)` |
| Client | MCU → Proxy | `ros2/act_cli_cancel` | `call` | `(id, goal_id: u32)` → `CancelResponse: u8` |

---

## Example benchmarks

### modulino_joy
throttled @100Hz
```bash
arduino@ventunoq:~$ ros2 topic hz /joy/data_raw
average rate: 98.551
        min: 0.008s max: 0.012s std dev: 0.00091s window: 100
average rate: 98.647
        min: 0.008s max: 0.012s std dev: 0.00096s window: 199
average rate: 98.876
        min: 0.006s max: 0.015s std dev: 0.00104s window: 299
average rate: 98.783
        min: 0.006s max: 0.015s std dev: 0.00103s window: 398
```
free running
```bash
arduino@ventunoq:~$ ros2 topic hz /joy/data_raw
average rate: 188.635
min: 0.002s max: 0.008s std dev: 0.00095s window: 190
average rate: 196.125
min: 0.001s max: 0.009s std dev: 0.00099s window: 394
average rate: 194.481
min: 0.001s max: 0.009s std dev: 0.00101s window: 586
average rate: 190.689
min: 0.001s max: 0.009s std dev: 0.00100s window: 766
```
