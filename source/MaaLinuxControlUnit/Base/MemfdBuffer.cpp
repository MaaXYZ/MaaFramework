#include "MemfdBuffer.h"

#include <fcntl.h>
#include <format>
#include <sys/mman.h>
#include <unistd.h>

#include "MaaUtils/Logger.h"
#include "MaaUtils/Uuid.h"

MAA_CTRL_UNIT_NS_BEGIN

MemfdBuffer::MemfdBuffer(int size, Protection protection)
    : size_(size)
{
    LogDebug << "Creating new shm buffer" << VAR(size);
    if (create_buffer(protection)) {
        available_ = true;
    }
    else {
        LogError << "Failed to create shm buffer";
    }
}

MemfdBuffer::MemfdBuffer(int width, int height, int stride)
    : size_(height * stride)
{
    LogDebug << "Creating new shm buffer" << VAR(width) << VAR(height) << VAR(stride);
    if (create_buffer(Protection::None)) {
        available_ = true;
    }
    else {
        LogError << "Failed to create shm buffer";
    }
}

MemfdBuffer::~MemfdBuffer()
{
    if (fd_ < 0) {
        return;
    }
    LogDebug << "Closing buffer" << VAR(fd_);
    if (ptr_) {
        munmap(ptr_, size_);
        ptr_ = nullptr;
    }
    close(fd_);
}

bool MemfdBuffer::create_buffer(Protection protection)
{
    constexpr std::string_view kDefaultBufferName = "maafw-wl-buffer-{}";
    const std::string name = std::format(kDefaultBufferName, make_uuid());
    const bool seal_shrink = protection == Protection::SealShrink;
    const unsigned int flags = seal_shrink ? MFD_CLOEXEC | MFD_ALLOW_SEALING : MFD_CLOEXEC;
    fd_ = memfd_create(name.c_str(), flags);
    if (fd_ < 0) {
        LogError << "Failed to create memfd";
        return false;
    }
    if (const int ret = ftruncate(fd_, size_); ret < 0) {
        LogError << "Failed to allocate buffer";
        close(fd_);
        fd_ = -1;
        return false;
    }
    if (seal_shrink && fcntl(fd_, F_ADD_SEALS, F_SEAL_SHRINK) < 0) {
        LogError << "Failed to seal memfd against shrinking";
        return false;
    }
    ptr_ = mmap(nullptr, size_, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, 0);
    if (ptr_ == MAP_FAILED) {
        LogError << "Failed to mmap buffer";
        ptr_ = nullptr;
        return false;
    }
    LogDebug << "Created new buffer" << VAR(fd_);
    return true;
}

MAA_CTRL_UNIT_NS_END
