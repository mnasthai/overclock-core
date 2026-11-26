// random.cpp —— 混沌型脚本 bot：确定性伪随机乱动，偶尔乱砍乱冲。
#include <cstdio>
#include <cstdlib>

int main() {
    char line[1024];
    while (fgets(line, sizeof line, stdin)) {
        int t, me, x0, y0, hp0, m0, x1, y1, hp1, m1, zx0, zy0, zx1, zy1;
        if (sscanf(line, "%d %d %d %d %d %d %d %d %d %d %d %d %d %d",
                   &t, &me, &x0, &y0, &hp0, &m0, &x1, &y1, &hp1, &m1,
                   &zx0, &zy0, &zx1, &zy1) != 14) continue;
        unsigned h = (unsigned)t * 2654435761u + (unsigned)me * 40503u;
        int dx = (int)((h >> 7) % 2001) - 1000;
        int dy = (int)((h >> 17) % 2001) - 1000;
        if (dx == 0 && dy == 0) dx = 1;
        int r = (int)((h >> 3) % 100);
        if (r < 6) {
            printf("A %d %d\n", dx, dy);
        } else if (r < 10) {
            printf("D %d %d\n", dx, dy);
        } else {
            printf("M %d %d\n", dx, dy);
        }
        fflush(stdout);
    }
    return 0;
}
