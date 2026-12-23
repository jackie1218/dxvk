#pragma once

#include <atomic>

#include "../com/com_include.h"

#include "../thread.h"
#include "../util_likely.h"

namespace dxvk::sync {

  /**
   * \brief Recursive spinlock
   * 
   * Implements a spinlock that can be acquired
   * by the same thread multiple times.
   */
  class RecursiveSpinlock {

  public:

    void lock() {
      uint32_t threadId = dxvk::this_thread::get_id();

      if (m_owner.load(std::memory_order_relaxed) == threadId) {
        m_counter += 1;
        return;
      }

      uint32_t expected = 0u;

      if (likely(m_owner.compare_exchange_weak(expected, threadId,
          std::memory_order_acquire, std::memory_order_relaxed)))
        return;

      lockContested(threadId);
    }

    void unlock() {
      if (likely(m_counter == 0))
        m_owner.store(0u, std::memory_order_release);
      else
        m_counter -= 1;
    }

    bool try_lock() {
      uint32_t threadId = dxvk::this_thread::get_id();

      if (m_owner.load(std::memory_order_relaxed) == threadId) {
        m_counter += 1;
        return true;
      }

      uint32_t expected = 0u;

      return likely(m_owner.compare_exchange_strong(expected, threadId,
        std::memory_order_acquire, std::memory_order_relaxed));
    }

  private:

    std::atomic<uint32_t> m_owner   = { 0u };
    uint32_t              m_counter = { 0u };

    void lockContested(uint32_t threadId);
    
  };

}
