#include <string>
#include <vector>
#include <cstdio>
int probe() { std::string s = "x"; std::vector<int> v{1,2}; std::printf("%s %zu\n", s.c_str(), v.size()); return 0; }
