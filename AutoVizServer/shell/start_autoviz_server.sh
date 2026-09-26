#!/usr/bin/env bash
# ROS 2 Humble 的 setup.bash 会读取可选的未定义环境变量，不能启用 nounset (-u)。
set -eo pipefail

WORKSPACE_DIR="/home/nvidia/AutoVizServer"
ROBOT_WS_DIR="/home/nvidia/robot_ws"

cd "${WORKSPACE_DIR}"
source /opt/ros/humble/setup.bash
source "${ROBOT_WS_DIR}/install/setup.bash"
source "${WORKSPACE_DIR}/install/setup.bash"

# custom_msgs was rebuilt independently from this workspace. Ensure its C++
# type-support implementations are globally visible before rclcpp creates
# subscriptions.
CUSTOM_MSGS_LIB_DIR="${ROBOT_WS_DIR}/install/custom_msgs/lib"
CUSTOM_MSGS_TYPESUPPORT_CPP="${CUSTOM_MSGS_LIB_DIR}/libcustom_msgs__rosidl_typesupport_cpp.so"
CUSTOM_MSGS_TYPESUPPORT_FASTRTPS_CPP="${CUSTOM_MSGS_LIB_DIR}/libcustom_msgs__rosidl_typesupport_fastrtps_cpp.so"
CUSTOM_MSGS_TYPESUPPORT_INTROSPECTION_CPP="${CUSTOM_MSGS_LIB_DIR}/libcustom_msgs__rosidl_typesupport_introspection_cpp.so"

for typesupport_library in \
    "${CUSTOM_MSGS_TYPESUPPORT_CPP}" \
    "${CUSTOM_MSGS_TYPESUPPORT_FASTRTPS_CPP}" \
    "${CUSTOM_MSGS_TYPESUPPORT_INTROSPECTION_CPP}"; do
    if [[ ! -f "${typesupport_library}" ]]; then
        echo "Missing custom_msgs type-support library: ${typesupport_library}" >&2
        exit 1
    fi
done

export LD_PRELOAD="${CUSTOM_MSGS_TYPESUPPORT_CPP}:${CUSTOM_MSGS_TYPESUPPORT_FASTRTPS_CPP}:${CUSTOM_MSGS_TYPESUPPORT_INTROSPECTION_CPP}${LD_PRELOAD:+:${LD_PRELOAD}}"

# 使用 exec 让 systemd 直接跟踪 ros2 launch 进程，并将 SIGINT 正确传递给 ROS。
exec ros2 launch autoviz_server autoviz_server.launch.py
