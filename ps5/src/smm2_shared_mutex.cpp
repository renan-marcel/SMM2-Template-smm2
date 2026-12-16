// std::shared_mutex's out-of-line members: the SDK's libc++.a was built without them, and the Vulkan
// renderer's allocator (nvn/vulkan/vma.cpp) uses one. Same algorithm as libc++'s src/shared_mutex.cpp.
#include <mutex>
#include <shared_mutex>

_LIBCPP_BEGIN_NAMESPACE_STD

__shared_mutex_base::__shared_mutex_base() : __state_(0) {}

void __shared_mutex_base::lock() {
    unique_lock<mutex> lk(__mut_);
    while (__state_ & __write_entered_) __gate1_.wait(lk);
    __state_ |= __write_entered_;
    while (__state_ & __n_readers_) __gate2_.wait(lk);
}

void __shared_mutex_base::unlock() {
    lock_guard<mutex> _(__mut_);
    __state_ = 0;
    __gate1_.notify_all();
}

void __shared_mutex_base::lock_shared() {
    unique_lock<mutex> lk(__mut_);
    while ((__state_ & __write_entered_) || (__state_ & __n_readers_) == __n_readers_) __gate1_.wait(lk);
    unsigned num_readers = (__state_ & __n_readers_) + 1;
    __state_ &= ~__n_readers_;
    __state_ |= num_readers;
}

void __shared_mutex_base::unlock_shared() {
    lock_guard<mutex> _(__mut_);
    unsigned num_readers = (__state_ & __n_readers_) - 1;
    __state_ &= ~__n_readers_;
    __state_ |= num_readers;
    if (__state_ & __write_entered_) {
        if (num_readers == 0) __gate2_.notify_one();
    } else if (num_readers == __n_readers_ - 1) {
        __gate1_.notify_one();
    }
}

_LIBCPP_END_NAMESPACE_STD
