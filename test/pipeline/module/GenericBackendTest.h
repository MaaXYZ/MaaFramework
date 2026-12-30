#pragma once

#include <filesystem>

bool test_generic_backend(
    const std::filesystem::path& exe_dir,
    const std::filesystem::path& testset_dir,
    const std::filesystem::path& work_dir);
