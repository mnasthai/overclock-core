// hunter.cpp —— 追击型脚本 bot：朝对手跑，近了就砍，中距离偶尔冲刺。
// 协议：stdin 每步一行观测，stdout 每步一行动作。
#include <cstdio>
#include <cstdlib>

int main() {
    char line[1024];
    while (fgets(line, sizeof line, stdin)) {
        // 观测中的角色字段已按自己、对手排列。
        int t, me, sx, sy, shp, smode, ox, oy, ohp, omode, zx0, zy0, zx1, zy1;
        if (sscanf(line, "%d %d %d %d %d %d %d %d %d %d %d %d %d %d",
                   &t, &me, &sx, &sy, &shp, &smode, &ox, &oy, &ohp, &omode,
                   &zx0, &zy0, &zx1, &zy1) != 14) continue;
        int dx = ox - sx, dy = oy - sy;
        long long d2 = (long long)dx * dx + (long long)dy * dy;
        if (d2 <= 1100LL * 1100) {
            printf("A %d %d\n", dx, dy);
        } else if (d2 <= 2700LL * 2700 && (t % 9) == 0) {
            printf("D %d %d\n", dx, dy);
        } else {
            printf("M %d %d\n", dx, dy);
        }
        fflush(stdout);
    }
    return 0;
}
