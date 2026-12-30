# Genesis 9 Rotation Dictionary (measured)

Measured live from a Genesis 9 figure by `calibrate_rotations` (each axis rotated by its step from the neutral pose; motion of all descendant bones and keypoints recorded).
Figure frame: **x = figure-left, y = up, z = forward**. 'Positive' means increasing the DAZ control value. `measured` is the fitted rotation for the applied step (it equals the step when the measurement is consistent).

Axes measured: 311, locked (range 0): 103.

| Bone | Axis | Limits (deg) | Positive value | Rotation axis (figure frame) | Measured step |
|---|---|---|---|---|---|
| hip | x | -180 to 180 | swings the limb backward | [1, 0, 0] | 9.9 / 10 |
| hip | y | -180 to 180 | twists the limb about its own axis | [0, 1, 0] | 9.9 / 10 |
| hip | z | -180 to 180 | swings the limb to figure-left | [0, 0, 1] | 9.9 / 10 |
| pelvis | x | -25 to 25 | swings the limb backward | [1, 0, 0] | 9.9 / 10 |
| pelvis | y | -15 to 15 | twists the limb about its own axis | [0.01, 1, 0] | 9.9 / 10 |
| pelvis | z | -10 to 10 | swings the limb to figure-left | [-0.01, 0, 1] | 9.9 / 10 |
| l_thigh | x | -115 to 35 | swings the limb backward | [0.99, 0.05, -0.09] | 9.9 / 10 |
| l_thigh | y | -75 to 75 | twists the limb about its own axis | [-0.03, 1, 0.03] | 10 / 10 |
| l_thigh | z | -24 to 90 | swings the limb to figure-left | [0.08, -0.04, 1] | 10 / 10 |
| l_shin | x | -12 to 155 | swings the limb backward | [0.99, 0.05, -0.12] | 9.9 / 10 |
| l_shin | y | -25 to 10 | twists the limb about its own axis | [-0.01, 1, 0.06] | 10 / 10 |
| l_shin | z | -5 to 5 | swings the limb to figure-left | [0.11, -0.07, 0.99] | 5 / 5 |
| l_foot | x | -45 to 65 | swings the limb down and backward | [0.97, 0.01, -0.24] | 10 / 10 |
| l_foot | y | -25 to 10 | swings the limb to figure-left | [0.07, 0.94, 0.34] | 9.9 / 10 |
| l_foot | z | -45 to 30 | twists the limb about its own axis | [0.24, -0.35, 0.91] | 9.9 / 10 |
| l_toes | x | -60 to 40 | swings the limb down | [0.97, 0.01, -0.24] | 9.9 / 10 |
| l_toes | z | -10 to 10 | swings the limb down | [0.25, 0.01, 0.97] | 9.9 / 10 |
| l_bigtoe1 | x | -65 to 45 | swings the limb down | [0.56, 0.15, -0.82] | 12.6 / 10 |
| l_bigtoe1 | y | -15 to 15 | swings the limb to figure-left and backward | [0.04, 0.98, 0.18] | 10 / 10 |
| l_bigtoe1 | z | -5 to 5 | rotates the limb about axis (-0.02, 0.90, 0.43) | [-0.02, 0.9, 0.43] | 0.2 / 5 |
| l_bigtoe2 | x | -30 to 60 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_indextoe1 | x | -65 to 45 | swings the limb down | [0.79, 0.1, -0.6] | 10.8 / 10 |
| l_indextoe1 | y | -15 to 15 | swings the limb to figure-left | [0.14, 0.8, 0.59] | 11 / 10 |
| l_indextoe1 | z | -5 to 5 | rotates the limb about axis (-0.22, 0.95, -0.23) | [-0.22, 0.95, -0.23] | 0.2 / 5 |
| l_indextoe2 | x | -30 to 60 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_midtoe1 | x | -65 to 45 | swings the limb down | [0.98, 0.02, -0.2] | 9.9 / 10 |
| l_midtoe1 | y | -15 to 15 | swings the limb to figure-left | [0.08, 0.9, 0.43] | 10.1 / 10 |
| l_midtoe1 | z | -5 to 5 | rotates the limb about axis (-0.39, 0.92, -0.01) | [-0.39, 0.92, -0.01] | 0.2 / 5 |
| l_midtoe2 | x | -30 to 60 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_ringtoe1 | x | -65 to 45 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_ringtoe1 | y | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_ringtoe1 | z | -5 to 5 | rotates in place (no descendant bones; see landmark effects) | None |  / 5 |
| l_ringtoe2 | x | -30 to 60 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_pinkytoe1 | x | -65 to 45 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_pinkytoe1 | y | -15 to 20 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_pinkytoe1 | z | -5 to 5 | rotates in place (no descendant bones; see landmark effects) | None |  / 5 |
| l_pinkytoe2 | x | -30 to 60 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_metatarsal | x | -25 to 35 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_metatarsal | y | -15 to 10 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_metatarsal | z | -25 to 20 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_thightwist1 | y | -180 to 180 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_thightwist2 | y | -180 to 180 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_thigh | x | -115 to 35 | swings the limb backward | [0.99, -0.05, 0.09] | 9.9 / 10 |
| r_thigh | y | -75 to 75 | twists the limb about its own axis | [0.05, 1, 0.04] | 9.9 / 10 |
| r_thigh | z | -90 to 24 | swings the limb to figure-left | [-0.1, -0.02, 1] | 9.9 / 10 |
| r_shin | x | -12 to 155 | swings the limb backward | [0.99, -0.05, 0.12] | 9.9 / 10 |
| r_shin | y | -10 to 25 | twists the limb about its own axis | [0.06, 1, 0.08] | 9.9 / 10 |
| r_shin | z | -5 to 5 | swings the limb to figure-left | [-0.13, -0.06, 0.99] | 5 / 5 |
| r_foot | x | -45 to 65 | swings the limb down and backward | [0.97, -0.01, 0.24] | 10 / 10 |
| r_foot | y | -10 to 25 | swings the limb to figure-left | [-0.08, 0.93, 0.35] | 10 / 10 |
| r_foot | z | -30 to 45 | twists the limb about its own axis | [-0.23, -0.35, 0.91] | 9.9 / 10 |
| r_toes | x | -60 to 40 | swings the limb down | [0.97, -0.01, 0.24] | 9.9 / 10 |
| r_toes | z | -10 to 10 | swings the limb up | [-0.24, 0, 0.97] | 10 / 10 |
| r_bigtoe1 | x | -65 to 45 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_bigtoe1 | y | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_bigtoe1 | z | -5 to 5 | rotates in place (no descendant bones; see landmark effects) | None |  / 5 |
| r_bigtoe2 | x | -30 to 60 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_indextoe1 | x | -65 to 45 | swings the limb down | [0.96, 0.09, -0.27] | 11.7 / 10 |
| r_indextoe1 | y | -15 to 15 | swings the limb to figure-left | [0.19, 0.75, -0.63] | 16.7 / 10 |
| r_indextoe1 | z | -5 to 5 | rotates the limb about axis (-0.01, 0.93, 0.36) | [-0.01, 0.93, 0.36] | 0.2 / 5 |
| r_indextoe2 | x | -30 to 60 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_midtoe1 | x | -65 to 45 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_midtoe1 | y | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_midtoe1 | z | -5 to 5 | rotates in place (no descendant bones; see landmark effects) | None |  / 5 |
| r_midtoe2 | x | -30 to 60 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_ringtoe1 | x | -65 to 45 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_ringtoe1 | y | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_ringtoe1 | z | -5 to 5 | rotates in place (no descendant bones; see landmark effects) | None |  / 5 |
| r_ringtoe2 | x | -30 to 60 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_pinkytoe1 | x | -65 to 45 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_pinkytoe1 | y | -20 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_pinkytoe1 | z | -5 to 5 | rotates in place (no descendant bones; see landmark effects) | None |  / 5 |
| r_pinkytoe2 | x | -30 to 60 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_metatarsal | x | -25 to 35 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_metatarsal | y | -10 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_metatarsal | z | -20 to 25 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_thightwist1 | y | -180 to 180 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_thightwist2 | y | -180 to 180 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| spine1 | x | -20 to 35 | swings the limb forward | [1, 0, 0] | 9.9 / 10 |
| spine1 | y | -15 to 15 | twists the limb about its own axis | [-0.01, 1, 0] | 9.9 / 10 |
| spine1 | z | -15 to 15 | swings the limb to figure-right | [0.01, 0, 1] | 9.9 / 10 |
| spine2 | x | -25 to 40 | twists the limb about its own axis | [1, 0, 0] | 9.9 / 10 |
| spine2 | y | -20 to 20 | swings the limb backward | [-0.01, 1, 0] | 9.9 / 10 |
| spine2 | z | -24 to 24 | swings the limb up | [0.01, 0, 1] | 9.9 / 10 |
| spine3 | x | -25 to 35 | twists the limb about its own axis | [1, 0, 0] | 9.9 / 10 |
| spine3 | y | -12 to 12 | swings the limb backward | [-0.01, 1, 0] | 9.9 / 10 |
| spine3 | z | -20 to 20 | swings the limb up | [0.01, 0, 1] | 9.9 / 10 |
| spine4 | x | -15 to 15 | swings the limb backward | [1, 0, 0] | 9.9 / 10 |
| spine4 | y | -10 to 10 | swings the limb backward | [0, 1, 0] | 9.9 / 10 |
| spine4 | z | -10 to 10 | swings the limb up and to figure-left | [0, 0, 1] | 9.9 / 10 |
| l_shoulder | x | -30 to 30 | swings the limb backward | [1, 0.03, -0.02] | 10 / 10 |
| l_shoulder | y | -26 to 17 | swings the limb backward | [-0.02, 1, -0.04] | 9.9 / 10 |
| l_shoulder | z | -10 to 55 | swings the limb up and to figure-left | [0.04, 0, 1] | 9.9 / 10 |
| l_upperarm | x | -95 to 80 | twists the limb about its own axis | [0.68, -0.74, 0.02] | 9.9 / 10 |
| l_upperarm | y | -110 to 40 | swings the limb backward | [0.75, 0.67, 0.03] | 10 / 10 |
| l_upperarm | z | -40 to 90 | swings the limb up and to figure-left | [-0.04, 0, 1] | 9.9 / 10 |
| l_forearm | x | -90 to 80 | twists the limb about its own axis | [0.72, -0.65, 0.24] | 9.9 / 10 |
| l_forearm | y | -135 to 20 | swings the limb backward | [0.67, 0.74, 0.02] | 9.9 / 10 |
| l_hand | x | -10 to 10 | twists the limb about its own axis | [0.71, -0.66, 0.25] | 9.9 / 10 |
| l_hand | y | -28 to 30 | swings the limb backward | [0.68, 0.74, 0.01] | 9.9 / 10 |
| l_hand | z | -70 to 80 | swings the limb up and to figure-left | [-0.19, 0.16, 0.97] | 10 / 10 |
| l_hand_anchor | x | -180 to 180 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_hand_anchor | y | -180 to 180 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_hand_anchor | z | -180 to 180 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_thumb1 | x | -15 to 45 | twists the limb about its own axis | [0.21, -0.56, 0.8] | 10 / 10 |
| l_thumb1 | y | -26 to 40 | swings the limb backward and down | [0.98, 0.15, -0.14] | 10 / 10 |
| l_thumb1 | z | -20 to 20 | swings the limb to figure-left | [-0.04, 0.83, 0.56] | 10 / 10 |
| l_thumb2 | y | -15 to 65 | swings the limb backward and down | [0.95, 0.13, -0.29] | 10 / 10 |
| l_thumb3 | y | -20 to 90 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_indexmetacarpal | y | -3 to 4 | swings the limb backward | [0.74, 0.68, 0.03] | 4 / 4 |
| l_indexmetacarpal | z | -4 to 4 | swings the limb to figure-left and up | [-0.2, 0.18, 0.96] | 4 / 4 |
| l_index1 | x | -5 to 5 | twists the limb about its own axis | [0.62, -0.77, 0.14] | 5 / 5 |
| l_index1 | y | -18 to 12 | swings the limb backward | [0.75, 0.66, 0.05] | 10 / 10 |
| l_index1 | z | -95 to 50 | swings the limb to figure-left and up | [-0.11, 0.05, 0.99] | 9.9 / 10 |
| l_index2 | z | -105 to 12 | swings the limb to figure-left and up | [-0.1, 0.09, 0.99] | 10 / 10 |
| l_index3 | z | -90 to 20 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_midmetacarpal | y | -3 to 3 | swings the limb backward | [0.73, 0.69, 0.02] | 3 / 3 |
| l_midmetacarpal | z | -4 to 4 | swings the limb to figure-left and up | [-0.1, 0.07, 0.99] | 4 / 4 |
| l_mid1 | x | -5 to 5 | twists the limb about its own axis | [0.67, -0.74, 0.07] | 5 / 5 |
| l_mid1 | y | -12 to 12 | swings the limb backward | [0.74, 0.67, 0.03] | 9.9 / 10 |
| l_mid1 | z | -95 to 50 | swings the limb up and to figure-left | [-0.07, 0.03, 1] | 9.9 / 10 |
| l_mid2 | z | -105 to 12 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_mid3 | z | -90 to 20 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_ringmetacarpal | y | -3 to 3 | swings the limb backward | [0.75, 0.66, 0.02] | 3 / 3 |
| l_ringmetacarpal | z | -4 to 4 | swings the limb to figure-left and up | [-0.02, -0.01, 1] | 4 / 4 |
| l_ring1 | x | -5 to 5 | twists the limb about its own axis | [0.64, -0.77, -0.02] | 5 / 5 |
| l_ring1 | y | -12 to 12 | swings the limb backward | [0.78, 0.63, 0.03] | 10 / 10 |
| l_ring1 | z | -95 to 50 | swings the limb to figure-left and up | [-0.02, -0.02, 1] | 10 / 10 |
| l_ring2 | z | -105 to 12 | swings the limb to figure-left and up | [0.01, -0.11, 0.99] | 10 / 10 |
| l_ring3 | z | -90 to 20 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_pinkymetacarpal | y | -4 to 3 | swings the limb backward | [0.81, 0.59, 0.01] | 3 / 3 |
| l_pinkymetacarpal | z | -4 to 4 | swings the limb to figure-left and up | [0.07, -0.11, 0.99] | 4 / 4 |
| l_pinky1 | x | -5 to 5 | twists the limb about its own axis | [0.65, -0.76, -0.08] | 5 / 5 |
| l_pinky1 | y | -12 to 18 | swings the limb backward | [0.78, 0.62, 0.03] | 10 / 10 |
| l_pinky1 | z | -95 to 50 | swings the limb up and to figure-left | [0, -0.05, 1] | 10 / 10 |
| l_pinky2 | z | -105 to 12 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_pinky3 | z | -90 to 20 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_forearmtwist1 | x | -180 to 180 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_forearmtwist2 | x | -180 to 180 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_upperarmtwist1 | x | -180 to 180 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_upperarmtwist2 | x | -180 to 180 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_shoulder | x | -30 to 30 | swings the limb backward | [1, -0.03, 0.02] | 10 / 10 |
| r_shoulder | y | -17 to 26 | swings the limb forward | [0.04, 1, 0.04] | 10 / 10 |
| r_shoulder | z | -55 to 10 | swings the limb to figure-left and down | [-0.08, 0, 1] | 10 / 10 |
| r_upperarm | x | -95 to 80 | twists the limb about its own axis | [0.68, 0.74, -0.02] | 9.9 / 10 |
| r_upperarm | y | -40 to 110 | swings the limb forward | [-0.74, 0.67, 0.02] | 9.9 / 10 |
| r_upperarm | z | -90 to 40 | swings the limb to figure-left and down | [0.02, 0, 1] | 10 / 10 |
| r_forearm | x | -90 to 80 | twists the limb about its own axis | [0.72, 0.65, -0.24] | 9.9 / 10 |
| r_forearm | y | -20 to 135 | swings the limb forward | [-0.66, 0.75, 0.02] | 10 / 10 |
| r_hand | x | -10 to 10 | twists the limb about its own axis | [0.71, 0.66, -0.25] | 9.9 / 10 |
| r_hand | y | -30 to 28 | swings the limb forward | [-0.66, 0.75, 0.03] | 10 / 10 |
| r_hand | z | -80 to 70 | swings the limb to figure-left and down | [0.19, 0.13, 0.97] | 9.9 / 10 |
| r_hand_anchor | x | -180 to 180 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_hand_anchor | y | -180 to 180 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_hand_anchor | z | -180 to 180 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_thumb1 | x | -15 to 45 | twists the limb about its own axis | [0.21, 0.56, -0.8] | 10 / 10 |
| r_thumb1 | y | -40 to 26 | swings the limb up and forward | [-0.97, 0.17, -0.17] | 9.9 / 10 |
| r_thumb1 | z | -20 to 20 | swings the limb to figure-left | [0.05, 0.81, 0.59] | 9.9 / 10 |
| r_thumb2 | y | -65 to 15 | swings the limb forward and up | [-0.99, -0.08, -0.14] | 10.4 / 10 |
| r_thumb3 | y | -90 to 20 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_indexmetacarpal | y | -4 to 3 | swings the limb forward | [-0.75, 0.67, 0.03] | 3 / 3 |
| r_indexmetacarpal | z | -4 to 4 | swings the limb to figure-left and down | [0.21, 0.19, 0.96] | 4 / 4 |
| r_index1 | x | -5 to 5 | twists the limb about its own axis | [0.62, 0.77, -0.14] | 5 / 5 |
| r_index1 | y | -12 to 18 | swings the limb forward | [-0.79, 0.61, 0.06] | 10 / 10 |
| r_index1 | z | -50 to 95 | swings the limb to figure-left and down | [0.16, 0.1, 0.98] | 10 / 10 |
| r_index2 | z | -12 to 105 | swings the limb to figure-left and down | [0.08, 0.05, 1] | 9.9 / 10 |
| r_index3 | z | -20 to 90 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_midmetacarpal | y | -3 to 3 | swings the limb forward | [-0.74, 0.67, 0.03] | 3 / 3 |
| r_midmetacarpal | z | -4 to 4 | swings the limb to figure-left and down | [0.11, 0.09, 0.99] | 4 / 4 |
| r_mid1 | x | -5 to 5 | twists the limb about its own axis | [0.67, 0.74, -0.07] | 5 / 5 |
| r_mid1 | y | -12 to 12 | swings the limb forward | [-0.74, 0.68, 0.03] | 10 / 10 |
| r_mid1 | z | -50 to 95 | swings the limb to figure-left and down | [0.07, 0.03, 1] | 9.9 / 10 |
| r_mid2 | z | -12 to 105 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_mid3 | z | -20 to 90 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_ringmetacarpal | y | -3 to 3 | swings the limb forward | [-0.76, 0.64, 0.02] | 3 / 3 |
| r_ringmetacarpal | z | -4 to 4 | swings the limb to figure-left and down | [0.04, 0.01, 1] | 4 / 4 |
| r_ring1 | x | -5 to 5 | twists the limb about its own axis | [0.64, 0.77, 0.02] | 5 / 5 |
| r_ring1 | y | -12 to 12 | swings the limb forward | [-0.75, 0.66, 0.03] | 10 / 10 |
| r_ring1 | z | -50 to 95 | swings the limb to figure-left and down | [0, -0.05, 1] | 9.9 / 10 |
| r_ring2 | z | -12 to 105 | swings the limb to figure-left and down | [-0.06, -0.17, 0.98] | 10 / 10 |
| r_ring3 | z | -20 to 90 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_pinkymetacarpal | y | -3 to 4 | swings the limb forward | [-0.82, 0.57, 0.01] | 4 / 4 |
| r_pinkymetacarpal | z | -4 to 4 | swings the limb to figure-left and down | [-0.05, -0.09, 0.99] | 4 / 4 |
| r_pinky1 | x | -5 to 5 | twists the limb about its own axis | [0.65, 0.76, 0.08] | 5 / 5 |
| r_pinky1 | y | -18 to 12 | swings the limb forward | [-0.73, 0.68, 0.04] | 10 / 10 |
| r_pinky1 | z | -50 to 95 | swings the limb to figure-left and down | [-0.05, -0.11, 0.99] | 9.9 / 10 |
| r_pinky2 | z | -12 to 105 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_pinky3 | z | -20 to 90 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_forearmtwist1 | x | -180 to 180 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_forearmtwist2 | x | -180 to 180 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_upperarmtwist1 | x | -180 to 180 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_upperarmtwist2 | x | -180 to 180 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| neck1 | x | -25 to 40 | swings the limb forward and down | [1, 0, 0] | 9.9 / 10 |
| neck1 | y | -22 to 22 | twists the limb about its own axis | [-0.03, 0.99, 0.15] | 10 / 10 |
| neck1 | z | -40 to 40 | swings the limb to figure-right | [0.03, -0.15, 0.99] | 10 / 10 |
| neck2 | x | -27 to 24 | swings the limb forward and down | [1, 0, 0] | 9.9 / 10 |
| neck2 | y | -22 to 22 | twists the limb about its own axis | [-0.04, 0.99, 0.15] | 10 / 10 |
| neck2 | z | -10 to 10 | swings the limb to figure-right | [0.04, -0.15, 0.99] | 10 / 10 |
| head | x | -30 to 25 | swings the limb down and forward | [1, 0, 0] | 9.9 / 10 |
| head | y | -22 to 22 | swings the limb to figure-left | [-0.02, 1, 0.01] | 10 / 10 |
| head | z | -20 to 20 | swings the limb to figure-right | [0.02, -0.01, 1] | 10 / 10 |
| upperteeth | x | -180 to 180 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| upperteeth | y | -180 to 180 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| upperteeth | z | -180 to 180 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| lowerjaw | x | -10 to 35 | swings the limb down and backward | [1, 0, 0] | 9.9 / 10 |
| lowerjaw | y | -12 to 12 | swings the limb to figure-left | [0, 0.92, 0.4] | 9.9 / 10 |
| lowerteeth | x | -180 to 180 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| lowerteeth | y | -180 to 180 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| lowerteeth | z | -180 to 180 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_lipcorner | x | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_lipcorner | y | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_lipcorner | z | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_liplower | x | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_liplower | y | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_liplower | z | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| liplowermiddle | x | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| liplowermiddle | y | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| liplowermiddle | z | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_liplower | x | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_liplower | y | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_liplower | z | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_lipcorner | x | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_lipcorner | y | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_lipcorner | z | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_cheeklower | x | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_cheeklower | y | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_cheeklower | z | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_cheeklower | x | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_cheeklower | y | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_cheeklower | z | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| chin | x | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| chin | y | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| chin | z | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_browinner | x | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_browinner | y | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_browinner | z | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_browouter | x | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_browouter | y | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_browouter | z | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_browinner | x | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_browinner | y | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_browinner | z | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_browouter | x | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_browouter | y | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_browouter | z | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| centerbrow | x | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| centerbrow | y | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| centerbrow | z | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_eyelidupper | x | -15 to 55 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_eyelidupper | y | -5 to 5 | rotates in place (no descendant bones; see landmark effects) | None |  / 5 |
| l_eyelidupper | z | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_eyelidlower | x | -10 to 20 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_eyelidlower | y | -5 to 5 | rotates in place (no descendant bones; see landmark effects) | None |  / 5 |
| l_eyelidlower | z | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_eyelidupper | x | -15 to 55 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_eyelidupper | y | -5 to 5 | rotates in place (no descendant bones; see landmark effects) | None |  / 5 |
| r_eyelidupper | z | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_eyelidlower | x | -10 to 20 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_eyelidlower | y | -5 to 5 | rotates in place (no descendant bones; see landmark effects) | None |  / 5 |
| r_eyelidlower | z | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_squint | x | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_squint | y | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_squint | z | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_squint | x | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_squint | y | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_squint | z | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_cheek | x | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_cheek | y | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_cheek | z | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_cheek | x | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_cheek | y | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_cheek | z | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_nostril | x | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_nostril | y | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_nostril | z | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_nostril | x | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_nostril | y | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_nostril | z | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| lipuppermiddle | x | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| lipuppermiddle | y | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| lipuppermiddle | z | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_lipupper | x | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_lipupper | y | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_lipupper | z | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_lipupper | x | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_lipupper | y | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_lipupper | z | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_infraorbital | x | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_infraorbital | y | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_infraorbital | z | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_infraorbital | x | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_infraorbital | y | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_infraorbital | z | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_eye | x | -30 to 30 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_eye | y | -30 to 40 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_eye | z | -180 to 180 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_eye | x | -30 to 30 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_eye | y | -40 to 30 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_eye | z | -180 to 180 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_ear | x | -10 to 30 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_ear | y | -30 to 10 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_ear | z | -10 to 10 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_ear | x | -10 to 30 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_ear | y | -10 to 30 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_ear | z | -10 to 10 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_pectoral | x | -10 to 10 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_pectoral | y | -10 to 10 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| l_pectoral | z | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_pectoral | x | -10 to 10 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_pectoral | y | -10 to 10 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
| r_pectoral | z | -15 to 15 | rotates in place (no descendant bones; see landmark effects) | None |  / 10 |
