// BAR native simulation core (GPL v2 or later).
//
// A stack of plain values that lives inside its owner until it outgrows N: what
// a script thread keeps its locals on. Starting a thread allocates nothing.
#pragma once

#include <cstddef>
#include <cstring>
#include <type_traits>
#include <vector>

namespace barsim {

template <typename T, size_t N>
class SmallStack {
	static_assert(std::is_trivially_copyable_v<T>);

public:
	SmallStack() : data_(inline_) {}
	SmallStack(const SmallStack&) = delete;
	SmallStack& operator=(const SmallStack&) = delete;
	SmallStack& operator=(SmallStack&& o) noexcept {
		if (this == &o) return *this;
		size_ = o.size_;
		if (o.data_ == o.inline_) {
			clear();
			size_ = o.size_;
			std::memcpy(static_cast<void*>(inline_), o.inline_, size_ * sizeof(T));
		} else {
			big_ = std::move(o.big_);
			data_ = big_.data();
			capacity_ = big_.size();
			o.clear();
		}
		o.size_ = 0;
		return *this;
	}

	size_t size() const { return size_; }
	size_t capacity() const { return capacity_; }
	// (a size up to the capacity, the values above the old size as they are)
	void set_size(size_t n) { size_ = n; }
	bool empty() const { return size_ == 0; }
	T* data() { return data_; }
	const T* data() const { return data_; }
	T& operator[](size_t i) { return data()[i]; }
	const T& operator[](size_t i) const { return data()[i]; }
	T& back() { return data()[size_ - 1]; }
	const T& back() const { return data()[size_ - 1]; }
	T* begin() { return data(); }
	T* end() { return data() + size_; }
	const T* begin() const { return data(); }
	const T* end() const { return data() + size_; }
	void push_back(const T& v) {
		if (size_ == capacity_) Grow(v); else data_[size_++] = v;
	}
	void pop_back() { --size_; }
	void clear() {
		size_ = 0;
		if (data_ == inline_) return;
		big_.clear();
		data_ = inline_;
		capacity_ = N;
	}
	// (only ever to a smaller size)
	void shrink(size_t n) { if (n < size_) size_ = n; }
	template <typename It>
	void assign(It first, It last) {
		clear();
		for (; first != last; ++first) push_back(*first);
	}

private:
	void Grow(T v) {
		std::vector<T> more(capacity_ * 2);
		std::memcpy(static_cast<void*>(more.data()), data_, size_ * sizeof(T));
		big_.swap(more);
		data_ = big_.data();
		capacity_ = big_.size();
		data_[size_++] = v;
	}

	T* data_;
	size_t capacity_ = N;
	size_t size_ = 0;
	std::vector<T> big_;
	T inline_[N];
};

}  // namespace barsim
