#pragma once

#include <atomic>

#include "com_include.h"

#include "../util_likely.h"
  
namespace dxvk {
  
  template<typename T>
  class NoWrapper : public T {

  public:

    virtual ~NoWrapper() { }

  };
  
  /**
   * \brief Reference-counted COM object
   *
   * This can serve as a templated base class for most
   * COM objects. It implements AddRef and Release from
   * \c IUnknown, and provides methods to increment and
   * decrement private references which are not visible
   * to the application.
   * 
   * Having two reference counters is sadly necessary
   * in order to not break games which steal internal
   * references if the refefence count of an object is
   + greater than they expect. DXVK sometimes requires
   * holding on to objects which the application wants
   * to delete.
   */
  template<typename Base>
  class ComObject : public Base {
    
  public:
    
    virtual ~ComObject() { }
    
    ULONG STDMETHODCALLTYPE AddRef() {
      uint32_t refCount = m_refCount.fetch_add(1u, std::memory_order_relaxed);
      if (unlikely(!refCount))
        AddRefPrivate();
      return refCount + 1;
    }
    
    ULONG STDMETHODCALLTYPE Release() {
      uint32_t refCount = m_refCount.fetch_sub(1u, std::memory_order_release) - 1u;
      if (unlikely(!refCount)) {
        std::atomic_thread_fence(std::memory_order_acquire);
        ReleasePrivate();
      }
      return refCount;
    }


    void AddRefPrivate() {
      m_refPrivate.fetch_add(1u, std::memory_order_relaxed);
    }


    void ReleasePrivate() {
      uint32_t refPrivate = m_refPrivate.fetch_sub(1u, std::memory_order_release) - 1u;
      if (unlikely(!refPrivate)) {
        std::atomic_thread_fence(std::memory_order_acquire);
        m_refPrivate.fetch_add(0x80000000u, std::memory_order_relaxed);
        delete this;
      }
    }

    ULONG GetPrivateRefCount() const {
      return m_refPrivate.load(std::memory_order_acquire);
    }

    bool HasLiveReferences() const {
      return bool(m_refCount.load(std::memory_order_acquire) | (m_refPrivate.load(std::memory_order_acquire) & 0x7FFFFFFF));
    }

  protected:
    
    std::atomic<uint32_t> m_refCount   = { 0ul };
    std::atomic<uint32_t> m_refPrivate = { 0ul };
    
  };

  /**
   * \brief Clamped, reference-counted COM object
   *
   * This version of ComObject ensures that the reference
   * count does not wrap around if a release happens at zero.
   * eg. [m_refCount = 0]
   *     Release()
   *     [m_refCount = 0]
   * This is a notable quirk of D3D9's COM implementation
   * and is relied upon by some games.
   */
  template<typename Base>
  class ComObjectClamp : public ComObject<Base> {

  public:

    ULONG STDMETHODCALLTYPE Release() {
      ULONG refCount = this->m_refCount.load(std::memory_order_relaxed);
      if (likely(refCount != 0ul)) {
        refCount = this->m_refCount.fetch_sub(1u, std::memory_order_release) - 1u;

        if (unlikely(refCount == 0ul)) {
          std::atomic_thread_fence(std::memory_order_acquire);
          this->ReleasePrivate();
        }
      }

      return refCount;
    }

  };
  
  template<typename T>
  inline void InitReturnPtr(T** ptr) {
    if (ptr != nullptr)
      *ptr = nullptr;
  }
  
}
