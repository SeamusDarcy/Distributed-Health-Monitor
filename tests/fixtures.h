#pragma once

#include <filesystem>
#include <fstream>
#include <string>

#include <gtest/gtest.h>

// an empty folder that only the current test uses
inline std::filesystem::path NewFixtureRoot() {
    const auto* test = testing::UnitTest::GetInstance()->current_test_info();
    const std::filesystem::path root =
        std::filesystem::path(testing::TempDir()) /
        (std::string(test->test_suite_name()) + "." + test->name());
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);
    return root;
}

// writes a fake file under root and returns root
inline std::filesystem::path WriteFixture(const std::filesystem::path& root,
                                          const std::filesystem::path& file,
                                          const std::string& contents) {
    std::filesystem::create_directories((root / file).parent_path());
    std::ofstream(root / file) << contents;
    return root;
}
