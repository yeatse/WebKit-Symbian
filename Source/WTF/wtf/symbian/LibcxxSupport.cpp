/*
 * Copyright (C) 2026 The symbian-webkit authors.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE AUTHORS ``AS IS'' AND ANY EXPRESS OR
 * IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
 * OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
 * IN NO EVENT SHALL THE AUTHORS BE LIABLE FOR ANY DIRECT, INDIRECT,
 * INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
 * NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

// Pieces of the C++ and C runtimes that WTF and JavaScriptCore reference
// but the symbian-platform SDK runtime does not provide.

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <exception>

// Open C's libm predates C99 log2. Weak, because newer SDK runtimes have these functions.
extern "C" __attribute__((weak)) double log2(double x)
{
    return log(x) * 1.44269504088896340736; // log2(e)
}

extern "C" __attribute__((weak)) float log2f(float x)
{
    // Calling log2 here can be folded back to log2f by the compiler.
    return static_cast<float>(log(static_cast<double>(x)) * 1.44269504088896340736);
}

// The SDK runtime has the other EABI float/int64 conversions, but not this one.
extern "C" __attribute__((weak)) long long __aeabi_f2lz(float value)
{
    return static_cast<long long>(static_cast<double>(value));
}

// Complex arithmetic as in C99 Annex G, for SDK runtimes that lack it.
extern "C" __attribute__((weak)) double _Complex __muldc3(double a, double b, double c, double d)
{
    double ac = a * c, bd = b * d, ad = a * d, bc = b * c;
    double real = ac - bd, imag = ad + bc;
    if (__builtin_isnan(real) && __builtin_isnan(imag)) {
        bool recalculate = false;
        auto clearNaN = [](double& value) {
            if (__builtin_isnan(value))
                value = __builtin_copysign(0.0, value);
        };
        auto box = [](double& value) {
            value = __builtin_copysign(__builtin_isinf(value) ? 1.0 : 0.0, value);
        };
        if (__builtin_isinf(a) || __builtin_isinf(b)) {
            box(a);
            box(b);
            clearNaN(c);
            clearNaN(d);
            recalculate = true;
        }
        if (__builtin_isinf(c) || __builtin_isinf(d)) {
            box(c);
            box(d);
            clearNaN(a);
            clearNaN(b);
            recalculate = true;
        }
        if (!recalculate && (__builtin_isinf(ac) || __builtin_isinf(bd) || __builtin_isinf(ad) || __builtin_isinf(bc))) {
            clearNaN(a);
            clearNaN(b);
            clearNaN(c);
            clearNaN(d);
            recalculate = true;
        }
        if (recalculate) {
            real = __builtin_inf() * (a * c - b * d);
            imag = __builtin_inf() * (a * d + b * c);
        }
    }
    return __builtin_complex(real, imag);
}

extern "C" __attribute__((weak)) double _Complex __divdc3(double a, double b, double c, double d)
{
    int scale = 0;
    double exponent = logb(fmax(fabs(c), fabs(d)));
    if (__builtin_isfinite(exponent)) {
        scale = static_cast<int>(exponent);
        c = scalbn(c, -scale);
        d = scalbn(d, -scale);
    }
    double denominator = c * c + d * d;
    double real = scalbn((a * c + b * d) / denominator, -scale);
    double imag = scalbn((b * c - a * d) / denominator, -scale);
    if (__builtin_isnan(real) && __builtin_isnan(imag)) {
        if (!denominator && (!__builtin_isnan(a) || !__builtin_isnan(b))) {
            real = __builtin_copysign(__builtin_inf(), c) * a;
            imag = __builtin_copysign(__builtin_inf(), c) * b;
        } else if ((__builtin_isinf(a) || __builtin_isinf(b)) && __builtin_isfinite(c) && __builtin_isfinite(d)) {
            a = __builtin_copysign(__builtin_isinf(a) ? 1.0 : 0.0, a);
            b = __builtin_copysign(__builtin_isinf(b) ? 1.0 : 0.0, b);
            real = __builtin_inf() * (a * c + b * d);
            imag = __builtin_inf() * (b * c - a * d);
        } else if (__builtin_isinf(exponent) && exponent > 0 && __builtin_isfinite(a) && __builtin_isfinite(b)) {
            c = __builtin_copysign(__builtin_isinf(c) ? 1.0 : 0.0, c);
            d = __builtin_copysign(__builtin_isinf(d) ? 1.0 : 0.0, d);
            real = 0.0 * (a * c + b * d);
            imag = 0.0 * (b * c - a * d);
        }
    }
    return __builtin_complex(real, imag);
}

_LIBCPP_BEGIN_NAMESPACE_STD
_LIBCPP_BEGIN_EXPLICIT_ABI_ANNOTATIONS

// libc++ declares these std::sort helpers as extern templates that live in
// the shared library (src/algorithm.cpp), which the SDK runtime does not
// include.
template <class Comp, class RandomAccessIterator>
void __sort(RandomAccessIterator first, RandomAccessIterator last, Comp comp)
{
    // As libc++'s src/algorithm.cpp: go straight to the introsort, because
    // __sort_dispatch routes arithmetic types back to this function.
    (void)comp;
    if (first == last)
        return;
    __less<> less;
    auto depthLimit = 2 * std::__bit_log2(std::__to_unsigned_like(last - first));
    std::__introsort<_ClassicAlgPolicy, __less<>&, RandomAccessIterator,
        __use_branchless_sort<__less<>, RandomAccessIterator>>(first, last, less, depthLimit);
}

template void __sort<__less<char>&, char*>(char*, char*, __less<char>&);
template void __sort<__less<wchar_t>&, wchar_t*>(wchar_t*, wchar_t*, __less<wchar_t>&);
template void __sort<__less<signed char>&, signed char*>(signed char*, signed char*, __less<signed char>&);
template void __sort<__less<unsigned char>&, unsigned char*>(unsigned char*, unsigned char*, __less<unsigned char>&);
template void __sort<__less<short>&, short*>(short*, short*, __less<short>&);
template void __sort<__less<unsigned short>&, unsigned short*>(unsigned short*, unsigned short*, __less<unsigned short>&);
template void __sort<__less<int>&, int*>(int*, int*, __less<int>&);
template void __sort<__less<unsigned>&, unsigned*>(unsigned*, unsigned*, __less<unsigned>&);
template void __sort<__less<long>&, long*>(long*, long*, __less<long>&);
template void __sort<__less<unsigned long>&, unsigned long*>(unsigned long*, unsigned long*, __less<unsigned long>&);
template void __sort<__less<long long>&, long long*>(long long*, long long*, __less<long long>&);
template void __sort<__less<unsigned long long>&, unsigned long long*>(unsigned long long*, unsigned long long*, __less<unsigned long long>&);
template void __sort<__less<float>&, float*>(float*, float*, __less<float>&);
template void __sort<__less<double>&, double*>(double*, double*, __less<double>&);
template void __sort<__less<long double>&, long double*>(long double*, long double*, __less<long double>&);

_LIBCPP_END_EXPLICIT_ABI_ANNOTATIONS
_LIBCPP_END_NAMESPACE_STD

_LIBCPP_BEGIN_UNVERSIONED_NAMESPACE_STD
_LIBCPP_BEGIN_EXPLICIT_ABI_ANNOTATIONS

// The runtime's <future> support refers to exception_ptr. Code here is built
// without exceptions, so an exception_ptr is never non-null.
exception_ptr::~exception_ptr() noexcept { }
exception_ptr::exception_ptr(const exception_ptr& other) noexcept
    : __ptr_(other.__ptr_)
{
}
exception_ptr& exception_ptr::operator=(const exception_ptr& other) noexcept
{
    __ptr_ = other.__ptr_;
    return *this;
}
[[noreturn]] void rethrow_exception(exception_ptr)
{
    abort();
}

_LIBCPP_END_EXPLICIT_ABI_ANNOTATIONS
_LIBCPP_END_UNVERSIONED_NAMESPACE_STD
