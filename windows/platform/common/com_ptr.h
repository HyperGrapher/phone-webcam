// SPDX-License-Identifier: MIT
#pragma once
// Minimal COM smart pointer (avoids a WRL / ATL dependency).
#include <unknwn.h>

#include <utility>

namespace phonecam {

template <class T>
class ComPtr {
 public:
  ComPtr() = default;
  ComPtr(const ComPtr& o) : p_(o.p_) { if (p_) p_->AddRef(); }
  ComPtr(ComPtr&& o) noexcept : p_(o.p_) { o.p_ = nullptr; }
  ~ComPtr() { Reset(); }
  ComPtr& operator=(const ComPtr& o) {
    if (this != &o) {
      Reset();
      p_ = o.p_;
      if (p_) p_->AddRef();
    }
    return *this;
  }
  ComPtr& operator=(ComPtr&& o) noexcept {
    if (this != &o) {
      Reset();
      p_ = o.p_;
      o.p_ = nullptr;
    }
    return *this;
  }
  void Reset() {
    if (p_) {
      p_->Release();
      p_ = nullptr;
    }
  }
  T* Get() const { return p_; }
  T* operator->() const { return p_; }
  explicit operator bool() const { return p_ != nullptr; }
  /// For out parameters: releases the current pointer first.
  T** Put() {
    Reset();
    return &p_;
  }
  void** PutVoid() { return reinterpret_cast<void**>(Put()); }
  template <class U>
  bool As(ComPtr<U>* out) const {
    if (!p_) return false;
    return SUCCEEDED(p_->QueryInterface(__uuidof(U), out->PutVoid()));
  }
  T* Detach() {
    T* t = p_;
    p_ = nullptr;
    return t;
  }

 private:
  T* p_ = nullptr;
};

}  // namespace phonecam
