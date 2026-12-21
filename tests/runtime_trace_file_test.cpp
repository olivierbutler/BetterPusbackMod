#include "../src/trace.cpp"
#include <cassert>
#include <string>

int main(int argc, char **argv)
{
    assert(argc == 2);
    std::string path = std::string(argv[1]) + "/exclusive.csv";
    FILE *fp = open_exclusive(path.c_str());
    assert(fp != nullptr);
    assert(std::fputs("preserve\n", fp) >= 0);
    assert(std::fclose(fp) == 0);

    errno = 0;
    assert(open_exclusive(path.c_str()) == nullptr);
    assert(errno == EEXIST);
    fp = std::fopen(path.c_str(), "rb");
    assert(fp != nullptr);
    char content[32] = {};
    assert(std::fread(content, 1, sizeof(content), fp) == 9);
    assert(std::strcmp(content, "preserve\n") == 0);
    assert(std::fclose(fp) == 0);

    path = std::string(argv[1]) + "/missing-parent/capture.csv";
    errno = 0;
    assert(open_exclusive(path.c_str()) == nullptr);
    assert(errno == ENOENT);
    return 0;
}
