// dev/tools/oracle.sh Maps build/maps --generate
#include "gizmos_data.h"

namespace mc::gizmo_data {
const Stroke neighbor{0x7f0000ffu, 4.0f};
const Stroke grid{0xff00ffffu, 1.0f};
const Stroke cell{0xff9b9b00u, 1.0f};
const Stroke major{0xffff3f3fu, 4.0f};
const Stroke section{0xffff3f3fu, 1.0f};
const Stroke body{0xffffffffu, 2.5f};
const Stroke saddle{0xff00ffffu, 2.5f};
const Stroke eyes{0xff0000ffu, 2.5f};
const Stroke dragon{0xff00ff3fu, 2.5f};
const Stroke dot{0xffffffffu, 2.0f};
const Stroke arrow{0xffff0000u, 2.5f};
const float eyePad = 0.01f, seatHeight = 0.0625f, nearPlane = -0.05f;
const float faceYaw[6] = {0,0,180,0,90,270,};
const float partSize[8][2] = {{1.0f,1.0f},{3.0f,3.0f},{5.0f,3.0f},{2.0f,2.0f},{2.0f,2.0f},{2.0f,2.0f},{4.0f,2.0f},{4.0f,2.0f},};
const int edges[12][2] = {{0,1},{0,2},{0,4},{1,3},{3,2},{2,6},{6,4},{4,5},{5,1},{6,7},{5,7},{3,7},};
}  // namespace mc::gizmo_data
