# Landmark Atlas (measured on Genesis 9)

Every image keypoint name maps to a point rigidly attached to a bone (local offset in that bone's frame, cm). `mesh` = measured from the rest-pose mesh; `bone` = derived from joint origins or finger-bone extrapolation.

Mesh trusted: True. Frame check: {'chinBelowNose_cm': 7.99, 'headTopAboveHeadOrigin_cm': 9.43, 'leftIsPlusX': True, 'leftShoulderX_cm': 13.63, 'noseForwardOfHeadOrigin_cm': 12.52, 'rightShoulderX_cm': -13.63}.

| Keypoint | Bone | Local offset (cm) | Source |
|---|---|---|---|
| brow | head | [0.56, 0.28, 10.45] | mesh |
| cheekbone_l | head | [6.55, -2.58, 5.57] | mesh |
| cheekbone_r | head | [-6.55, -2.58, 5.57] | mesh |
| chest | spine4 | [0, 0.2, 2.77] | bone |
| chin | head | [-0.01, -12.85, 8.2] | mesh |
| ear_l | head | [8.85, -2, -1.94] | mesh |
| ear_r | head | [-8.85, -2, -1.94] | mesh |
| eye_l | l_eye | [0, 0, 0] | bone |
| eye_r | r_eye | [0, 0, 0] | bone |
| head_center | head | [0, -1.71, 4.02] | mesh |
| head_top | head | [0, 9.43, -0.16] | mesh |
| hip | hip | [0, 0, 0] | bone |
| l_ankle | l_foot | [0, 0, 0] | bone |
| l_elbow | l_forearm | [0, 0, 0] | bone |
| l_hip | l_thigh | [0, 0, 0] | bone |
| l_index_tip | l_index3 | [1.2, -1.59, 0.18] | bone |
| l_knee | l_shin | [0, 0, 0] | bone |
| l_mid_tip | l_mid3 | [1.53, -2.03, 0.16] | bone |
| l_pinky_tip | l_pinky3 | [1.06, -1.22, -0.18] | bone |
| l_ring_tip | l_ring3 | [1.32, -1.63, -0.07] | bone |
| l_shoulder | l_upperarm | [0, 0, 0] | bone |
| l_thumb_tip | l_thumb3 | [0.84, -2.25, 1.51] | bone |
| l_toe | l_foot | [1.12, -4.8, 17.58] | mesh |
| l_wrist | l_hand | [0, 0, 0] | bone |
| neck | neck1 | [0, 0, 0] | bone |
| nose | head | [0, -4.86, 12.52] | mesh |
| r_ankle | r_foot | [0, 0, 0] | bone |
| r_elbow | r_forearm | [0, 0, 0] | bone |
| r_hip | r_thigh | [0, 0, 0] | bone |
| r_index_tip | r_index3 | [-1.18, -1.56, 0.18] | bone |
| r_knee | r_shin | [0, 0, 0] | bone |
| r_mid_tip | r_mid3 | [-1.5, -2, 0.16] | bone |
| r_pinky_tip | r_pinky3 | [-1.04, -1.2, -0.17] | bone |
| r_ring_tip | r_ring3 | [-1.3, -1.61, -0.07] | bone |
| r_shoulder | r_upperarm | [0, 0, 0] | bone |
| r_thumb_tip | r_thumb3 | [-0.83, -2.22, 1.48] | bone |
| r_toe | r_foot | [-1.12, -4.8, 17.58] | mesh |
| r_wrist | r_hand | [0, 0, 0] | bone |
