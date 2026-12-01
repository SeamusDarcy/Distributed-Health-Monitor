#include <sys/wait.h>

#include <array>
#include <cstdio>
#include <string>

#include <gtest/gtest.h>

TEST(AgentBinary, RefusesToStartWithoutAName) {
    // popen only captures stdout, so 2>&1 sends error messages there too
    FILE* pipe = popen(AGENT_PATH " 2>&1", "r");
    ASSERT_TRUE(pipe);
    std::string output;
    std::array<char, 256> line;
    while (std::fgets(line.data(), line.size(), pipe)) {
        output += line.data();
    }
    const int status = pclose(pipe);

    ASSERT_TRUE(WIFEXITED(status));
    EXPECT_EQ(WEXITSTATUS(status), 1);
    EXPECT_EQ(output, "--name is required\n");
}
