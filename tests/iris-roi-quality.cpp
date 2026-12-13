// SPDX-License-Identifier: GPL-2.0-only
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {
constexpr int width = 1280;
constexpr int height = 720;
constexpr int frame_count = 96;
constexpr int block = 8;
constexpr std::size_t frame_bytes = width * height * 3 / 2;

double score_block(const uint8_t *source, const uint8_t *decoded)
{
    int sum_source = 0;
    int sum_decoded = 0;
    int squared_source = 0;
    int squared_decoded = 0;
    int product = 0;
    for (int row = 0; row < block; ++row) {
        for (int column = 0; column < block; ++column) {
            const int a = source[row * width + column];
            const int b = decoded[row * width + column];
            sum_source += a;
            sum_decoded += b;
            squared_source += a * a;
            squared_decoded += b * b;
            product += a * b;
        }
    }

    constexpr double samples = block * block;
    constexpr double c1 = 6.5025;
    constexpr double c2 = 58.5225;
    const double mean_source = sum_source / samples;
    const double mean_decoded = sum_decoded / samples;
    const double var_source = squared_source / samples - mean_source * mean_source;
    const double var_decoded = squared_decoded / samples - mean_decoded * mean_decoded;
    const double covariance = product / samples - mean_source * mean_decoded;
    return ((2 * mean_source * mean_decoded + c1) * (2 * covariance + c2)) /
           ((mean_source * mean_source + mean_decoded * mean_decoded + c1) *
            (var_source + var_decoded + c2));
}

std::array<double, 2> score_frame(const uint8_t *source, const uint8_t *decoded)
{
    std::array<double, 2> score{};
    for (int row = 0; row < height; row += block) {
        for (int column = 0; column < width; column += block) {
            const auto offset = row * width + column;
            score[column >= width / 2] += score_block(source + offset, decoded + offset);
        }
    }
    constexpr int blocks_per_half = (width / 2 / block) * (height / block);
    for (auto &side : score)
        side /= blocks_per_half;
    return score;
}

void self_test()
{
    std::vector<uint8_t> source(frame_bytes);
    for (int row = 0; row < height; ++row)
        for (int column = 0; column < width; ++column)
            source[row * width + column] = (row + column) % 256;
    auto decoded = source;
    auto score = score_frame(source.data(), decoded.data());
    if (score[0] != 1.0 || score[1] != 1.0)
        throw std::runtime_error("Identical luma frames must score one");
    for (int row = 0; row < height; ++row)
        for (int column = width / 2; column < width; ++column)
            decoded[row * width + column] = 255 - decoded[row * width + column];
    score = score_frame(source.data(), decoded.data());
    if (score[0] != 1.0 || !std::isfinite(score[1]) || score[1] >= 0.5)
        throw std::runtime_error("The changed right region must score below the identical left");
    std::cout << "Iris ROI luma SSIM fixture passed\n";
}

void compare(const std::filesystem::path &input_path, const std::filesystem::path &decoded_path)
{
    for (const auto &path : {input_path, decoded_path})
        if (!std::filesystem::is_regular_file(path) ||
            std::filesystem::file_size(path) != frame_bytes * frame_count)
            throw std::runtime_error("Each raw file must contain exactly 96 1280×720 4:2:0 frames");
    std::ifstream input(input_path, std::ios::binary);
    std::ifstream decoded(decoded_path, std::ios::binary);
    std::vector<uint8_t> reference(frame_bytes), observed(frame_bytes);
    std::array<std::array<double, 2>, 2> sums{};
    for (int frame = 0; frame < frame_count; ++frame) {
        if (!input.read(reinterpret_cast<char *>(reference.data()), reference.size()) ||
            !decoded.read(reinterpret_cast<char *>(observed.data()), observed.size()))
            throw std::runtime_error("A raw frame could not be read");
        const auto score = score_frame(reference.data(), observed.data());
        auto &half = sums[frame >= frame_count / 2];
        for (std::size_t side = 0; side < score.size(); ++side)
            half[side] += score[side];
    }
    if (input.peek() != std::char_traits<char>::eof() || decoded.peek() != std::char_traits<char>::eof())
        throw std::runtime_error("Unexpected bytes after the final frame");
    const auto average = [](double total) { return total / (frame_count / 2); };
    std::cout << std::fixed << std::setprecision(7)
              << "frames=" << frame_count
              << " luma_ssim_left_first=" << average(sums[0][0])
              << " luma_ssim_left_second=" << average(sums[1][0])
              << " luma_ssim_right_first=" << average(sums[0][1])
              << " luma_ssim_right_second=" << average(sums[1][1]) << '\n';
}
} // namespace

int main(int argc, char **argv)
{
    try {
        if (argc == 2 && std::string_view(argv[1]) == "--self-test")
            self_test();
        else if (argc == 3)
            compare(argv[1], argv[2]);
        else
            throw std::runtime_error("Expected a reference NV12 file and a decoded I420 file");
    } catch (const std::exception &error) {
        std::cerr << "Iris ROI quality: " << error.what() << '\n';
        return 1;
    }
}
