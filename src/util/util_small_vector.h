#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <initializer_list>
#include <type_traits>
#include <utility>

#include "util_likely.h"

namespace dxvk {

/** Small vector state with stateful allocator */
template<typename Allocator, bool Stateless>
struct SmallVectorState {
  SmallVectorState(size_t initialCapacity, const Allocator& alloc)
  : capacity(initialCapacity), allocator(alloc) { }

  size_t capacity = 0;
  size_t size     = 0;

  Allocator allocator = { };

  Allocator& getAllocator() {
    return allocator;
  }

  void setAllocator(const Allocator& alloc) {
    allocator = alloc;
  }
};


/** Small vector state with stateless allocator. This avoids unnecessary
 *  padding that would otherwise be caused by an empty struct, and creates
 *  a new allocator instance on the fly instead. */
template<typename Allocator>
struct SmallVectorState<Allocator, true> {
  SmallVectorState(size_t initialCapacity, const Allocator&)
  : capacity(initialCapacity) { }

  size_t capacity = 0;
  size_t size     = 0;

  Allocator getAllocator() {
    return Allocator();
  }

  void setAllocator(const Allocator&) { }
};


/** Small vector container with embedded storage for a given number of
 *  elements. Largely functions as a drop-in replacement for std::vector. */
template<typename T, size_t N, typename Allocator = std::allocator<T>>
class small_vector {
  using storage = std::aligned_storage_t<sizeof(T), alignof(T)>;

  template<typename T_, size_t N_, typename Allocator_>
  friend class small_vector;
public:

  constexpr static size_t EmbeddedCapacity = N;

  using iterator = T*;
  using const_iterator = const T*;

  small_vector()
  : small_vector(Allocator()) { }

  /** Initialize small vector with allocator */
  explicit small_vector(const Allocator& alloc)
  : m_state(N, alloc) {
    /* Somewhat nonsensical since we will first populat the,
     * internal array anyway, but hides a GCC warning */
    u.m_ptr = nullptr;
  }

  /** Initialize small vector with size and default element value */
  explicit small_vector(size_t size, T value = T(), const Allocator& alloc = Allocator())
  : small_vector(alloc) {
    resize(size, std::move(value));
  }

  /** Initialize small vector from initializer list */
  small_vector(const std::initializer_list<T>& list, const Allocator& alloc = Allocator())
  : small_vector(alloc) {
    size_t count = list.size();
    reserve(count);

    T* dst = data();

    if constexpr (std::is_trivially_copyable_v<T>) {
      if (count)
        std::memcpy(static_cast<void*>(dst), static_cast<const void*>(list.begin()), count * sizeof(T));
      m_state.size = count;
    } else {
      for (auto iter = list.begin(); iter != list.end(); iter++)
        new (dst + m_state.size++) T(*iter);
    }
  }

  /** Move constructor. */
  small_vector(small_vector&& other)
  : m_state(N, other.m_state.getAllocator()) {
    move(std::move(other));
  }

  /** Move constructor from different small_vector type. */
  template<size_t N_, typename Allocator_>
  small_vector(small_vector<T, N_, Allocator_>&& other)
  : m_state(N, other.m_state.getAllocator()) {
    move(std::move(other));
  }

  /** Copy constructor. */
  small_vector(const small_vector& other)
  : m_state(N, Allocator()) {
    copy(other);
  }

  /** Copy constructor from different small_vector type. */
  template<size_t N_, typename Allocator_>
  small_vector(const small_vector<T, N_, Allocator_>& other)
  : m_state(N, Allocator()) {
    copy(other);
  }

  /** Move assignment. */
  small_vector& operator = (small_vector&& other) {
    free();
    move(std::move(other));
    return *this;
  }

  /** Move assignment from different small_vector type. */
  template<size_t N_, typename Allocator_>
  small_vector& operator = (small_vector<T, N_, Allocator_>&& other) {
    free();
    move(std::move(other));
    return *this;
  }

  /** Copy assignment. */
  small_vector& operator = (const small_vector& other) {
    if (this == &other)
      return *this;

    clear();
    copy(other);
    return *this;
  }

  /** Copy assignment from different small_vector type. */
  template<size_t N_, typename Allocator_>
  small_vector& operator = (const small_vector<T, N_, Allocator_>& other) {
    clear();
    copy(other);
    return *this;
  }

  ~small_vector() {
    free();
  }

  /** Pointer to underlying array */
  const T* data() const { return ptr(0); }
        T* data()       { return ptr(0); }

  /** Array size */
  size_t size() const {
    return m_state.size;
  }

  /** Checks whether array is empty. */
  bool empty() const {
    return !size();
  }

  /** Current capacity. Will always be greater
   *  or equal to \c EmbeddedCapacity. */
  size_t capacity() const {
    return m_state.capacity;
  }

  /** Checks whether array elements are embedded in the
   *  object itself or use a separate memory allocation. */
  bool is_embedded() const {
    return capacity() <= EmbeddedCapacity;
  }

  /** Allocates enough storage for \c n elements. */
  void reserve(size_t n) {
    if (likely(n <= capacity()))
      return;

    grow(n);
  }

  /** Creates the given number of elements. */
  void resize(size_t n, T value = T()) {
    reserve(n);

    T* base = data();
    size_t oldSize = size();

    if constexpr (!std::is_trivially_destructible_v<T>) {
      for (size_t i = n; i < oldSize; i++)
        std::launder(base + i)->~T();
    }

    for (size_t i = oldSize; i < n; i++)
      new (base + i) T(value);

    m_state.size = n;
  }

  /** Appends an element. */
  void push_back(const T& object) {
    if (unlikely(m_state.size == m_state.capacity))
      grow(m_state.size + 1);
    new (ptr(m_state.size++)) T(object);
  }

  /** Appends an element with move semantics. */
  void push_back(T&& object) {
    if (unlikely(m_state.size == m_state.capacity))
      grow(m_state.size + 1);
    new (ptr(m_state.size++)) T(std::move(object));
  }

  /** Constructs an element in-place at the end of the array. */
  template<typename... Args>
  T& emplace_back(Args&&... args) {
    if (unlikely(m_state.size == m_state.capacity))
      grow(m_state.size + 1);
    return *(new (ptr(m_state.size++)) T(std::forward<Args>(args)...));
  }

  /** Removes an element at a given index. */
  iterator erase(size_t idx) {
    T* base = data();
    size_t last = size() - 1;

    if constexpr (std::is_trivially_copyable_v<T>) {
      if (idx < last)
        std::memmove(static_cast<void*>(base + idx), static_cast<const void*>(base + idx + 1), (last - idx) * sizeof(T));
    } else {
      std::launder(base + idx)->~T();

      for (size_t i = idx; i < last; i++) {
        auto object = std::launder(base + i + 1);

        new (base + i) T(std::move(*object));
        if constexpr (!std::is_trivially_destructible_v<T>)
          object->~T();
      }
    }

    m_state.size = last;
    return base + idx;
  }

  /** Removes an element at a given iterator. */
  iterator erase(const T* iter) {
    return erase(std::distance(cbegin(), iter));
  }

  /** Inserts element at given iterator */
  iterator insert(const_iterator iter, const T& element) {
    auto ptr = insert(std::distance(cbegin(), iter));
    return new (ptr) T(element);
  }

  /** Move-inserts element at given iterator */
  iterator insert(const_iterator iter, T&& element) {
    auto ptr = insert(std::distance(cbegin(), iter));
    return new (ptr) T(std::move(element));
  }

  /** Removes last element from array. */
  void pop_back() {
    --m_state.size;

    if constexpr (!std::is_trivially_destructible_v<T>)
      std::launder(ptr(m_state.size))->~T();
  }

  /** Removes all elements from array. Does
   *  not deallcate any storage. */
  void clear() {
    if constexpr (!std::is_trivially_destructible_v<T>) {
      T* base = data();

      for (size_t i = size(); i > 0; i--)
        std::launder(base + (i - 1))->~T();
    }

    m_state.size = 0;
  }

  /** Moves array to an allocation of exactly the required
   *  size, or to embedded storage if possible. */
  void shrink_to_fit() {
    if (is_embedded() || size() == capacity())
      return;

    auto oldCapacity = capacity();
    auto oldStorage = u.m_ptr;
    size_t count = size();

    /* Capacity must be at least as large as the embedded storage */
    m_state.capacity = std::max(count, EmbeddedCapacity);

    if (!is_embedded())
      u.m_ptr = m_state.getAllocator().allocate(capacity());

    T* dst = data();

    if constexpr (std::is_trivially_copyable_v<T>) {
      if (count)
        std::memcpy(static_cast<void*>(dst), static_cast<const void*>(oldStorage), count * sizeof(T));
    } else {
      for (size_t i = 0u; i < count; i++) {
        new (dst + i) T(std::move(oldStorage[i]));
        if constexpr (!std::is_trivially_destructible_v<T>)
          oldStorage[i].~T();
      }
    }

    m_state.getAllocator().deallocate(oldStorage, oldCapacity);
  }

  /** Provides unchecked access to elements */
  const T& operator [] (size_t idx) const { return *ptr(idx); }
        T& operator [] (size_t idx)       { return *ptr(idx); }

  /** Iterator begin/end. */
  T* begin() { return ptr(0); }
  T* end() { return begin() + size(); }

  /** Constant iterator begin/end. */
  const T* begin() const { return ptr(0); }
  const T* end() const { return begin() + size(); }

  const T* cbegin() const { return begin(); }
  const T* cend() const { return end(); }

  const T& front() const { return *ptr(0); }
        T& front()       { return *ptr(0); }

  const T& back() const { return *ptr(size() - 1); }
        T& back()       { return *ptr(size() - 1); }

private:

  SmallVectorState<Allocator, std::allocator_traits<Allocator>::is_always_equal::value> m_state;

  union {
    T*      m_ptr;
    storage m_data[N];
  } u;

  /** Computes ideal capacity for given size. */
  size_t pick_capacity(size_t n) {
    size_t newCapacity = capacity();

    while (newCapacity < n)
      newCapacity *= 2;

    return newCapacity;
  }

  /** Cold path for growing storage to hold at least \c n elements. */
#if defined(__GNUC__)
  __attribute__((noinline))
#elif defined(_MSC_VER)
  __declspec(noinline)
#endif
  void grow(size_t n) {
    n = pick_capacity(n);

    T* newData = m_state.getAllocator().allocate(n);
    T* oldData = data();
    size_t count = size();

    if constexpr (std::is_trivially_copyable_v<T>) {
      if (count)
        std::memcpy(static_cast<void*>(newData), static_cast<const void*>(oldData), count * sizeof(T));
    } else {
      for (size_t i = 0; i < count; i++) {
        auto object = std::launder(oldData + i);

        new (&newData[i]) T(std::move(*object));
        if constexpr (!std::is_trivially_destructible_v<T>)
          object->~T();
      }
    }

    if (!is_embedded())
      m_state.getAllocator().deallocate(u.m_ptr, capacity());

    m_state.capacity = n;
    u.m_ptr = newData;
  }

  /** Retrieves raw pointer to element. Must be laundered
   *  before use since it may point to local storage. */
  T* ptr(size_t idx) {
    return is_embedded()
      ? reinterpret_cast<T*>(u.m_data + idx)
      : u.m_ptr + idx;
  }

  const T* ptr(size_t idx) const {
    return is_embedded()
      ? reinterpret_cast<const T*>(u.m_data + idx)
      : u.m_ptr + idx;
  }

  /** Frees all elements and deallocates storage. */
  void free() {
    if constexpr (!std::is_trivially_destructible_v<T>) {
      T* base = data();
      size_t count = size();

      for (size_t i = 0; i < count; i++)
        std::launder(base + i)->~T();
    }

    if (!is_embedded())
      m_state.getAllocator().deallocate(u.m_ptr, capacity());

    m_state.capacity = N;
    m_state.size = 0;
  }

  /** Convenience method to move from another vector, assumes
   *  that the destination vector is empty. */
  template<size_t N_, typename Allocator_>
  void move(small_vector<T, N_, Allocator_>&& other) {
    /* We may inherit the data pointer if there is one,
     * so we need to inherit the allocator as well. */
    if constexpr (std::is_same_v<Allocator, Allocator_>)
      m_state.setAllocator(other.m_state.getAllocator());

    if (!std::is_same_v<Allocator, Allocator_> || other.capacity() <= std::max(N, N_)) {
      /* Move individual elements if the source capacity is not
       * greater than either vector's embedded capacity, since
       * the capacity determines which storage to use. */
      size_t count = other.size();
      reserve(count);

      T* dst = data();
      T* src = other.data();

      if constexpr (std::is_trivially_copyable_v<T>) {
        if (count)
          std::memcpy(static_cast<void*>(dst), static_cast<const void*>(src), count * sizeof(T));
      } else {
        for (size_t i = 0; i < count; i++) {
          auto object = std::launder(src + i);

          new (dst + i) T(std::move(*object));
          if constexpr (!std::is_trivially_destructible_v<T>)
            object->~T();
        }
      }

      m_state.size = std::exchange(other.m_state.size, size_t(0));
    } else {
      /* Move the storage itself without reallocating any memory. */
      m_state.capacity = std::exchange(other.m_state.capacity, N_);
      m_state.size = std::exchange(other.m_state.size, size_t(0));
      u.m_ptr = std::exchange(other.u.m_ptr, nullptr);
    }
  }

  /** Convenience method to copy from another vector, assumes
   *  that the destination vector is empty. */
  template<size_t N_, typename Allocator_>
  void copy(const small_vector<T, N_, Allocator_>& other) {
    size_t count = other.size();
    reserve(count);

    T* dst = data();
    const T* src = other.data();

    if constexpr (std::is_trivially_copyable_v<T>) {
      if (count)
        std::memcpy(static_cast<void*>(dst), static_cast<const void*>(src), count * sizeof(T));
    } else {
      for (size_t i = 0; i < count; i++)
        new (dst + i) T(*std::launder(src + i));
    }

    m_state.size = count;
  }

  /** Ensures free element at given index */
  T* insert(size_t idx) {
    size_t last = size();
    reserve(last + 1u);

    T* base = data();

    if constexpr (std::is_trivially_copyable_v<T>) {
      if (last > idx)
        std::memmove(static_cast<void*>(base + idx + 1u), static_cast<const void*>(base + idx), (last - idx) * sizeof(T));
    } else {
      while (last > idx) {
        auto prev = std::launder(base + (last - 1u));
        new (base + last--) T(std::move(*prev));
        if constexpr (!std::is_trivially_destructible_v<T>)
          prev->~T();
      }
    }

    m_state.size++;
    return base + idx;
  }

};

}
