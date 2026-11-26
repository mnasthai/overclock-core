// duelist.cpp —— 抓后手的脚本 bot：
//   对手在收势（mode==2 且 ph 已过判定帧）→ 冲进去砍；
//   对手能出手的距离 → 先退开；
//   中距离 → 保持 1.4 米左右绕圈。
#include <cstdio>
#include <cstdlib>

static int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

int main() {
    char line[1024];
    while (fgets(line, sizeof line, stdin)) {
        // 观测中的角色字段已按自己、对手排列。
        int t, me, sx, sy, shp, smode, ox, oy, ohp, omode, zx0, zy0, zx1, zy1, sph, oph;
        if (sscanf(line, "%d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d",
                   &t, &me, &sx, &sy, &shp, &smode, &ox, &oy, &ohp, &omode,
                   &zx0, &zy0, &zx1, &zy1, &sph, &oph) != 16) continue;
        int dx = ox - sx, dy = oy - sy;
        long long d2 = (long long)dx * dx + (long long)dy * dy;

        // 贴边先回中场
        const int SAFE = 800;
        int cx = (zx0 + zx1) / 2, cy = (zy0 + zy1) / 2;
        if (sx < zx0 + SAFE || sx > zx1 - SAFE || sy < zy0 + SAFE || sy > zy1 - SAFE) {
            printf("M %d %d\n", clampi(cx - sx, -1000, 1000), clampi(cy - sy, -1000, 1000));
            fflush(stdout);
            continue;
        }

        // 对手在收势（判定帧之后）：冲进去砍
        bool recovering = (omode == 2 && oph >= 5);
        if (recovering) {
            printf("A %d %d\n", dx, dy);
            fflush(stdout);
            continue;
        }

        // 对手正在起手/已经近了：退
        if (omode == 2 || d2 < 1300LL * 1300) {
            printf("M %d %d\n", -dx, -dy);
            fflush(stdout);
            continue;
        }
        // 中距离：先靠近到 1.4 米
        if (d2 > 2200LL * 2200) {
            printf("M %d %d\n", dx, dy);
        } else {
            // 绕圈（垂直方向），等对手出手
            printf("M %d %d\n", -dy, dx);
        }
        fflush(stdout);
    }
    return 0;
}
