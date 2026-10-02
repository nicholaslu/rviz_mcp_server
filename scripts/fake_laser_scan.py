#!/usr/bin/env python3
# Copyright 2026 Open Source Robotics Foundation, Inc.
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

"""
Publish a LaserScan of a wobbling room, and nothing that places it.

This is the setup for the question the MCP server exists to answer: why does
my LaserScan not show? The scan is in the frame `laser`; unless asked to, this
publishes no transform from `laser` to anything, so with RViz's Fixed Frame set
to `map` the LaserScan display reports `No transform from [laser] to [map]`
and draws nothing.

    python3 fake_laser_scan.py                # the scan alone: the display fails
    python3 fake_laser_scan.py --with-tf      # also map -> laser: the display works

`--with-tf` publishes the transform as a static one, so it can be started or
left out between runs of this script without anything else to clean up.
"""

import argparse
import math
import sys

import rclpy
from rclpy.node import Node
from rclpy.qos import qos_profile_sensor_data
from sensor_msgs.msg import LaserScan


def make_scan(node, frame, phase, rays):
    """Build one scan: a ring about 3 m out, with a bulge that moves round it."""
    scan = LaserScan()
    scan.header.stamp = node.get_clock().now().to_msg()
    scan.header.frame_id = frame
    scan.angle_min = -math.pi
    scan.angle_max = math.pi
    scan.angle_increment = (scan.angle_max - scan.angle_min) / rays
    scan.time_increment = 0.0
    scan.scan_time = 0.1
    scan.range_min = 0.1
    scan.range_max = 10.0
    scan.ranges = [
        3.0 + 0.8 * math.sin(3.0 * (scan.angle_min + i * scan.angle_increment) + phase)
        for i in range(rays)
    ]
    return scan


class FakeLaserScan(Node):

    def __init__(self, topic, frame, rays, rate):
        super().__init__('fake_laser_scan')
        self.frame = frame
        self.rays = rays
        self.phase = 0.0
        self.publisher = self.create_publisher(LaserScan, topic, qos_profile_sensor_data)
        self.create_timer(1.0 / rate, self.publish)
        self.get_logger().info(f'Publishing {rays} rays on {topic} in frame "{frame}"')

    def publish(self):
        self.phase += 0.1
        self.publisher.publish(make_scan(self, self.frame, self.phase, self.rays))


def publish_static_transform(node, parent, child):
    from geometry_msgs.msg import TransformStamped
    from tf2_ros import StaticTransformBroadcaster

    transform = TransformStamped()
    transform.header.stamp = node.get_clock().now().to_msg()
    transform.header.frame_id = parent
    transform.child_frame_id = child
    transform.transform.rotation.w = 1.0
    broadcaster = StaticTransformBroadcaster(node)
    broadcaster.sendTransform(transform)
    node.get_logger().info(f'Publishing the static transform {parent} -> {child}')
    return broadcaster  # kept by the caller: it stops publishing when collected


def main():
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    parser.add_argument('--topic', default='/scan')
    parser.add_argument('--frame', default='laser', help='the frame the scan is in')
    parser.add_argument('--parent-frame', default='map', help='with --with-tf, the frame above it')
    parser.add_argument('--with-tf', action='store_true',
                        help='also publish a static transform parent-frame -> frame')
    parser.add_argument('--rays', type=int, default=360)
    parser.add_argument('--rate', type=float, default=10.0, help='scans per second')
    parser.add_argument('--check', action='store_true',
                        help='build one scan, check it, and exit without publishing')
    args = parser.parse_args()

    rclpy.init()
    try:
        if args.check:
            node = rclpy.create_node('fake_laser_scan_check')
            scan = make_scan(node, args.frame, 0.0, args.rays)
            assert len(scan.ranges) == args.rays
            assert all(scan.range_min <= r <= scan.range_max for r in scan.ranges)
            print(f'ok: {len(scan.ranges)} rays, frame "{scan.header.frame_id}", '
                  f'ranges {min(scan.ranges):.2f}..{max(scan.ranges):.2f} m')
            node.destroy_node()
            return 0

        node = FakeLaserScan(args.topic, args.frame, args.rays, args.rate)
        broadcaster = None
        if args.with_tf:
            broadcaster = publish_static_transform(node, args.parent_frame, args.frame)
        else:
            node.get_logger().info(
                f'No transform for "{args.frame}" is published: a display fixed to '
                f'"{args.parent_frame}" cannot draw this scan')
        try:
            rclpy.spin(node)
        except KeyboardInterrupt:
            pass
        del broadcaster
        node.destroy_node()
    finally:
        if rclpy.ok():
            rclpy.shutdown()
    return 0


if __name__ == '__main__':
    sys.exit(main())
