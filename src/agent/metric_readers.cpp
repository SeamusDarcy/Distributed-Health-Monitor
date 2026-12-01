#include "metric_readers.h"

#include <fstream>
#include <sstream>

#include <absl/strings/str_cat.h>

absl::StatusOr<std::string> ReadFile(const std::filesystem::path& root,
                                     const std::filesystem::path& file) {
    const std::filesystem::path path = root / file;
    std::ifstream stream(path);
    if (!stream) {
        return absl::NotFoundError(absl::StrCat("could not open ", path.string()));
    }
    std::ostringstream contents;
    contents << stream.rdbuf();
    return contents.str();
}
