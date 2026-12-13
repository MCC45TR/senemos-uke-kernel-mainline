// SPDX-License-Identifier: GPL-2.0-only
// Exercise Cliffs encoder controls and keep the bitstream for quality checks.
#include <linux/videodev2.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <vector>

namespace {
constexpr unsigned Width = 1280;
constexpr unsigned Height = 720;
constexpr unsigned FrameCount = 96;
constexpr unsigned FramesPerSecond = 30;
constexpr v4l2_buf_type Raw = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
constexpr v4l2_buf_type Encoded = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
constexpr unsigned RoiDeltaQp = V4L2_CID_CODEC_BASE + 658;
constexpr unsigned RoiBlockSize = V4L2_CID_CODEC_BASE + 659;
constexpr unsigned BlurMode = V4L2_CTRL_CLASS_CODEC | 0x2010;
constexpr unsigned BlurResolution = V4L2_CTRL_CLASS_CODEC | 0x2011;
constexpr int BlurExternal = 1;

enum class Mode { Off, RoiLeft, RoiRight, RoiAlternate, BlurOff, BlurOn, BlurInvalid };

void require(bool good, const char *message)
{
    if (!good)
        throw std::runtime_error(message);
}

int ioctlRetry(int fd, unsigned long request, void *data)
{
    int ret;
    do {
        ret = ioctl(fd, request, data);
    } while (ret == -1 && errno == EINTR);
    return ret;
}

void checkedIoctl(int fd, unsigned long request, void *data, const char *name)
{
    if (ioctlRetry(fd, request, data) == -1)
        throw std::system_error(errno, std::generic_category(), name);
}

struct Device {
    int fd;
    explicit Device(const char *name) : fd(open(name, O_RDWR | O_NONBLOCK | O_CLOEXEC))
    {
        if (fd == -1)
            throw std::system_error(errno, std::generic_category(), name);
    }
    ~Device() { close(fd); }
    Device(const Device &) = delete;
    Device &operator=(const Device &) = delete;
};

struct Entry {
    void *data = MAP_FAILED;
    unsigned length = 0;
    bool queued = false;

    ~Entry()
    {
        if (data != MAP_FAILED)
            munmap(data, length);
    }
};

struct Queue {
    int fd;
    v4l2_buf_type type;
    std::vector<Entry> buffers;

    Queue(int device, v4l2_buf_type queueType) : fd(device), type(queueType)
    {
        v4l2_requestbuffers request{};
        request.type = type;
        request.memory = V4L2_MEMORY_MMAP;
        request.count = 6;
        checkedIoctl(fd, VIDIOC_REQBUFS, &request, "request buffers");
        require(request.count >= 4 && request.count <= 16, "Unexpected allocation count");
        buffers.resize(request.count);
        for (unsigned i = 0; i < buffers.size(); ++i) {
            v4l2_plane plane{};
            auto buffer = makeBuffer(plane, i);
            checkedIoctl(fd, VIDIOC_QUERYBUF, &buffer, "query buffer");
            auto &entry = buffers[i];
            entry.length = plane.length;
            entry.data = mmap(nullptr, plane.length, PROT_READ | PROT_WRITE,
                              MAP_SHARED, fd, plane.m.mem_offset);
            require(entry.data != MAP_FAILED, "Could not map V4L2 buffer");
        }
    }

    v4l2_buffer makeBuffer(v4l2_plane &plane, unsigned index = 0) const
    {
        v4l2_buffer buffer{};
        buffer.type = type;
        buffer.memory = V4L2_MEMORY_MMAP;
        buffer.length = 1;
        buffer.m.planes = &plane;
        buffer.index = index;
        return buffer;
    }

    void put(unsigned index, unsigned bytes = 0, unsigned frame = 0)
    {
        v4l2_plane plane{};
        plane.length = buffers.at(index).length;
        plane.bytesused = bytes;
        auto buffer = makeBuffer(plane, index);
        if (type == Raw) {
            buffer.timestamp.tv_sec = 1 + frame / FramesPerSecond;
            buffer.timestamp.tv_usec = (frame % FramesPerSecond) * 1000000 / FramesPerSecond;
        }
        checkedIoctl(fd, VIDIOC_QBUF, &buffer, "queue buffer");
        buffers[index].queued = true;
    }

    bool take(v4l2_buffer &buffer, v4l2_plane &plane)
    {
        buffer = makeBuffer(plane);
        if (ioctlRetry(fd, VIDIOC_DQBUF, &buffer) == -1) {
            if (errno == EAGAIN)
                return false;
            throw std::system_error(errno, std::generic_category(), "dequeue buffer");
        }
        auto &entry = buffers.at(buffer.index);
        require(entry.queued && !(buffer.flags & V4L2_BUF_FLAG_ERROR), "V4L2 queue reported failure");
        entry.queued = false;
        return true;
    }

    void streamOn(bool expectInvalid = false)
    {
        auto selectedType = type;
        if (expectInvalid) {
            require(ioctlRetry(fd, VIDIOC_STREAMON, &selectedType) == -1 && errno == EINVAL,
                    "Invalid blur resolution did not return EINVAL at stream setup");
            return;
        }
        checkedIoctl(fd, VIDIOC_STREAMON, &selectedType, "stream on");
    }
};

v4l2_pix_format_mplane configureFormat(int fd, v4l2_buf_type type, unsigned fourcc)
{
    v4l2_format format{};
    format.type = type;
    auto &pixels = format.fmt.pix_mp;
    pixels.width = Width;
    pixels.height = Height;
    pixels.pixelformat = fourcc;
    pixels.field = V4L2_FIELD_NONE;
    checkedIoctl(fd, VIDIOC_S_FMT, &format, "configure format");
    require(pixels.pixelformat == fourcc && pixels.num_planes == 1, "Unexpected Iris format");
    auto params = v4l2_streamparm{};
    params.type = type;
    auto &interval = type == Raw ? params.parm.output.timeperframe : params.parm.capture.timeperframe;
    interval = {1, FramesPerSecond};
    checkedIoctl(fd, VIDIOC_S_PARM, &params, "configure frame interval");
    return pixels;
}

void control(int fd, unsigned id, int value)
{
    v4l2_control setting{};
    setting.id = id;
    setting.value = value;
    checkedIoctl(fd, VIDIOC_S_CTRL, &setting, "set encode control");
}

unsigned queryBlockSize(int fd)
{
    std::uint8_t size = 0;
    v4l2_ext_control value{};
    value.id = RoiBlockSize;
    value.size = sizeof(size);
    value.ptr = &size;
    v4l2_ext_controls controls{};
    controls.count = 1;
    controls.controls = &value;
    checkedIoctl(fd, VIDIOC_G_EXT_CTRLS, &controls, "query ROI block size");
    return size;
}

int setRoi(int fd, std::vector<std::int8_t> &map, unsigned length, unsigned long command)
{
    v4l2_ext_control value{};
    value.id = RoiDeltaQp;
    value.size = length;
    value.ptr = map.data();
    v4l2_ext_controls controls{};
    controls.count = 1;
    controls.controls = &value;
    return ioctlRetry(fd, command, &controls);
}

void fillRoi(std::vector<std::int8_t> &map, unsigned columns, bool favourLeft)
{
    for (unsigned i = 0; i < map.size(); ++i) {
        const bool isLeft = i % columns < columns / 2;
        map[i] = isLeft == favourLeft ? -12 : 8;
    }
}

Mode parseMode(std::string_view name)
{
    if (name == "off")
        return Mode::Off;
    if (name == "left")
        return Mode::RoiLeft;
    if (name == "right")
        return Mode::RoiRight;
    if (name == "alternate")
        return Mode::RoiAlternate;
    if (name == "blur-off")
        return Mode::BlurOff;
    if (name == "blur-on")
        return Mode::BlurOn;
    if (name == "blur-invalid")
        return Mode::BlurInvalid;
    throw std::invalid_argument("Unknown test mode");
}

void encode(int fd, unsigned codec, Mode mode, std::ifstream &input, std::ofstream &output)
{
    configureFormat(fd, Encoded, codec);
    const auto raw = configureFormat(fd, Raw, V4L2_PIX_FMT_NV12);
    const unsigned stride = raw.plane_fmt[0].bytesperline;
    const unsigned size = raw.plane_fmt[0].sizeimage;
    require(stride == Width && raw.height >= Height &&
            size >= stride * raw.height * 3 / 2, "Unexpected NV12 plane layout");
    v4l2_selection crop{};
    crop.type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
    crop.target = V4L2_SEL_TGT_CROP;
    crop.r = {0, 0, Width, Height};
    checkedIoctl(fd, VIDIOC_S_SELECTION, &crop, "set visible image");
    require(crop.r.width == Width && crop.r.height == Height, "Unexpected crop");
    control(fd, V4L2_CID_MPEG_VIDEO_B_FRAMES, 0);
    control(fd, V4L2_CID_MPEG_VIDEO_GOP_SIZE, 24);
    control(fd, V4L2_CID_MPEG_VIDEO_HEADER_MODE, V4L2_MPEG_VIDEO_HEADER_MODE_JOINED_WITH_1ST_FRAME);
    control(fd, V4L2_CID_MPEG_VIDEO_BITRATE, 600000);
    control(fd, V4L2_CID_MPEG_VIDEO_BITRATE_PEAK, 900000);

    std::vector<std::int8_t> map;
    unsigned columns = 0;
    if (mode == Mode::RoiLeft || mode == Mode::RoiRight || mode == Mode::RoiAlternate) {
        const auto block = queryBlockSize(fd);
        require(block == (codec == V4L2_PIX_FMT_H264 ? 16 : 32), "Unexpected ROI block size");
        columns = (Width + block - 1) / block;
        map.resize(columns * ((Height + block - 1) / block));
        fillRoi(map, columns, mode != Mode::RoiRight);
        require(setRoi(fd, map, map.size() - 1, VIDIOC_S_EXT_CTRLS) == -1 && errno == EINVAL,
                "Iris accepted a short ROI map");
        require(setRoi(fd, map, map.size(), VIDIOC_TRY_EXT_CTRLS) == 0, "ROI validation failed");
        require(setRoi(fd, map, map.size(), VIDIOC_S_EXT_CTRLS) == 0, "Iris rejected the ROI map");
        std::cout << "roi_block=" << block << " roi_entries=" << map.size() << '\n';
    }
    if (mode == Mode::BlurOff) {
        control(fd, BlurMode, 0);
    } else if (mode == Mode::BlurOn || mode == Mode::BlurInvalid) {
        const unsigned blurWidth = mode == Mode::BlurOn ? Width / 2 : Width / 2 - 1;
        const unsigned blurHeight = Height / 2;
        control(fd, BlurMode, BlurExternal);
        control(fd, BlurResolution, (blurWidth << 16) | blurHeight);
        std::cout << "blur_resolution=" << blurWidth << 'x' << blurHeight << '\n';
    }

    Queue encoded(fd, Encoded);
    Queue source(fd, Raw);
    for (unsigned i = 0; i < encoded.buffers.size(); ++i)
        encoded.put(i);
    encoded.streamOn(mode == Mode::BlurInvalid);
    if (mode == Mode::BlurInvalid) {
        std::cout << "invalid_blur_resolution=EINVAL\n";
        return;
    }

    using Clock = std::chrono::steady_clock;
    std::array<Clock::time_point, FrameCount> queuedAt{};
    std::array<bool, FrameCount> timed{};
    std::vector<long long> latency;
    latency.reserve(FrameCount);
    unsigned submitted = 0;
    unsigned captured = 0;
    bool eos = false;
    bool stopped = false;
    auto submitFrames = [&](unsigned limit) {
        for (unsigned i = 0; i < source.buffers.size() && submitted < limit; ++i) {
            auto &entry = source.buffers[i];
            if (entry.queued)
                continue;
            require(entry.length >= size, "Short V4L2 input buffer");
            auto *data = static_cast<char *>(entry.data);
            std::memset(data, 16, stride * raw.height);
            std::memset(data + stride * raw.height, 128, size - stride * raw.height);
            input.read(data, Width * Height);
            input.read(data + stride * raw.height, Width * Height / 2);
            require(input.good(), "Missing input image data");
            queuedAt[submitted] = Clock::now();
            source.put(i, size, submitted++);
        }
    };

    const unsigned midpoint = FrameCount / 2;
    unsigned limit = mode == Mode::RoiAlternate ? midpoint : FrameCount;
    submitFrames(limit);
    source.streamOn();
    if (mode == Mode::BlurOn) {
        v4l2_control change{};
        change.id = BlurResolution;
        change.value = ((Width / 2 - 32) << 16) | (Height / 2);
        require(ioctlRetry(fd, VIDIOC_S_CTRL, &change) == -1 && errno == EBUSY,
                "Iris allowed a running session to change blur geometry");
        std::cout << "streaming_blur_change=EBUSY\n";
    }
    const auto started = Clock::now();
    while (!eos) {
        require(Clock::now() - started < std::chrono::seconds(12),
                "Iris encode time expired");
        const bool rawPending = std::any_of(source.buffers.begin(), source.buffers.end(),
                                            [](const auto &entry) { return entry.queued; });
        pollfd events{fd, static_cast<short>(POLLIN | (rawPending ? POLLOUT : 0)), 0};
        const int ready = poll(&events, 1, 250);
        require(ready >= 0 || errno == EINTR, "Poll error");
        v4l2_plane plane{};
        v4l2_buffer buffer{};
        while (source.take(buffer, plane))
            plane = {};
        plane = {};
        while (encoded.take(buffer, plane)) {
            const auto &entry = encoded.buffers.at(buffer.index);
            require(plane.data_offset <= plane.bytesused && plane.bytesused <= entry.length,
                    "Invalid coded buffer extent");
            if (plane.bytesused > plane.data_offset) {
                const auto dequeuedAt = Clock::now();
                const auto timestamp = (buffer.timestamp.tv_sec - 1) * 1000000LL + buffer.timestamp.tv_usec;
                const auto frame = (timestamp * FramesPerSecond + 500000) / 1000000;
                if (timestamp >= 0 && frame < submitted && !timed[frame]) {
                    timed[frame] = true;
                    latency.push_back(std::chrono::duration_cast<std::chrono::microseconds>(
                        dequeuedAt - queuedAt[frame]).count());
                }
                output.write(static_cast<const char *>(entry.data) + plane.data_offset,
                             plane.bytesused - plane.data_offset);
                require(output.good(), "Could not write encoded stream");
                ++captured;
            }
            eos = buffer.flags & V4L2_BUF_FLAG_LAST;
            if (eos)
                break;
            encoded.put(buffer.index);
            plane = {};
        }
        if (mode == Mode::RoiAlternate && limit == midpoint && captured == midpoint) {
            fillRoi(map, columns, false);
            require(setRoi(fd, map, map.size(), VIDIOC_S_EXT_CTRLS) == 0,
                    "Iris rejected the live ROI change");
            limit = FrameCount;
            std::cout << "live_roi_change_after_frame=" << captured << '\n';
        }
        submitFrames(limit);
        if (!stopped && submitted == FrameCount) {
            v4l2_encoder_cmd stop{};
            stop.cmd = V4L2_ENC_CMD_STOP;
            checkedIoctl(fd, VIDIOC_ENCODER_CMD, &stop, "drain encoder");
            stopped = true;
        }
    }
    require(captured == FrameCount, "Encoded frame count mismatch");
    auto type = Raw;
    checkedIoctl(fd, VIDIOC_STREAMOFF, &type, "stop raw queue");
    type = Encoded;
    checkedIoctl(fd, VIDIOC_STREAMOFF, &type, "stop encoded queue");
    std::cout << "encoded_frames=" << captured << " eos=1\n";
    std::sort(latency.begin(), latency.end());
    if (!latency.empty())
        std::cout << "queue_to_capture_samples=" << latency.size()
                  << " p50_us=" << latency[(50 * latency.size() - 1) / 100]
                  << " p95_us=" << latency[(95 * latency.size() - 1) / 100] << '\n';
}
}

int main(int argc, char **argv)
{
    try {
        require(argc == 6, "Usage: DEVICE h264|hevc MODE INPUT.nv12 OUTPUT\n"
                           "Modes: off, left, right, alternate, blur-off, blur-on, blur-invalid");
        const std::string_view codec = argv[2];
        const auto mode = parseMode(argv[3]);
        require(codec == "h264" || codec == "hevc", "Unknown codec");
        const Device device(argv[1]);
        v4l2_capability caps{};
        checkedIoctl(device.fd, VIDIOC_QUERYCAP, &caps, "query encoder");
        require(std::string_view(reinterpret_cast<const char *>(caps.driver)) == "iris_driver" &&
                (caps.device_caps & V4L2_CAP_VIDEO_M2M_MPLANE), "Expected the Iris mem2mem encoder");
        std::ifstream input(argv[4], std::ios::binary);
        std::ofstream output(argv[5], std::ios::binary);
        require(input.good() && output.good(), "Could not open input or output");
        encode(device.fd, codec == "h264" ? V4L2_PIX_FMT_H264 : V4L2_PIX_FMT_HEVC, mode, input, output);
    } catch (const std::exception &error) {
        std::cerr << "Iris encoder: " << error.what() << '\n';
        return 1;
    }
}
