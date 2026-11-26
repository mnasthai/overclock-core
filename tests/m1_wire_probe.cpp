// Independent process peer for the documented wire transcripts and referee edge cases.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    std::ofstream capture;
    std::string preamble, line, mode;
    int t=-1, remaining=0;
    while (std::getline(std::cin,line)) {
        if (line.compare(0,5,"SEAT ")==0) {
            int seat=-1;
            std::istringstream(line.substr(5)) >> seat;
            auto setting=std::getenv(("M1_PROBE_"+std::to_string(seat)).c_str());
            mode=setting?setting:"idle";
            auto dir=_wgetenv(L"M1_PROBE_DIR");
            if (!dir) return 2;
            capture.open(std::filesystem::path(dir) / ("seat"+std::to_string(seat)+".txt"),
                         std::ios::binary);
            if (!capture) return 3;
            capture << preamble;
        }
        if (capture.is_open()) capture << line << '\n';
        else preamble+=line+'\n';
        if (line.compare(0,4,"OBS ")==0) std::istringstream(line.substr(4)) >> t;
        if (line.compare(0,2,"E ")==0) std::istringstream(line.substr(2)) >> remaining;
        else if (remaining>0) --remaining;
        else continue;
        if (remaining!=0 || t<0) continue;
        capture.flush();
        if (mode=="exit" || (mode=="exit_after_scan" && t==10)) return 0;
        if (mode=="invalid") { std::cout << t << " 0 0 1 1000001 0\n" << std::flush; continue; }
        if (mode=="noise") {
            std::cout << t-1 << " 0 0 4 -1 0\n" << t+1 << " 0 0 4 -1 0\n"
                      << t << " 1 0 0 1 0 extra\n" << t << " 1 0 5 1 0\n";
        }
        bool fire=(mode=="pulse" || mode=="noise") && t==0;
        if (mode=="burst" || mode=="reverse") fire=t%26==0 || t%26==4 || t%26==8;
        int aim=fire ? (mode=="reverse"?-1:1) : 0;
        int act=int(fire);
        if (mode=="beacon" && (t==0 || t==4)) act=5;
        if (mode=="radar" && t==0) act=5;
        if (mode=="breaker") {
            if (t==0) act=1;
            if (t==1) act=5;
        }
        if (mode=="select" && t==0) act=12;
        if (mode=="select" && t==4) act=5;
        const int move_x = mode=="leave_fog_scan" && t>=10 ? 1 : 0;
        if (mode=="leave_fog_scan" && t==12) { act=3; aim=1; }
        std::cout << t << ' ' << move_x << " 0 " << act << ' ' << aim << " 0\n" << std::flush;
    }
}
