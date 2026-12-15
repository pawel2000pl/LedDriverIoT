/****************************************************************************************

                                       MIT License

            Copyright (c) 2025 - 2026 Pawel Bielecki [pbielecki2000@gmail.com]

       Permission is hereby granted, free of charge, to any person obtaining a copy
      of this software and associated documentation files (the "Software"), to deal
       in the Software without restriction, including without limitation the rights
        to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
          copies of the Software, and to permit persons to whom the Software is
                 furnished to do so, subject to the following conditions:

      The above copyright notice and this permission notice shall be included in all
                     copies or substantial portions of the Software.

        THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
         IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
       FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
          AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
      LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
      OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
                                        SOFTWARE.

****************************************************************************************/


#ifndef FIXED_POINT
#define FIXED_POINT

#include <limits>
#include <cstddef>
#include <cstdint>
#include <typeindex> // IWYU pragma: export
#include <type_traits>

#if defined(__has_include)
    #if __has_include(<version>)
        #include <version>
    #endif
#endif

// std::bit_cast (C++20) allows to read IEEE754 bits in a constexpr-friendly way without UB
#if defined(__cpp_lib_bit_cast) && (__cpp_lib_bit_cast >= 201806L)
    #include <bit>
    #define FIXED_POINT_HAS_BIT_CAST 1
#else
    #define FIXED_POINT_HAS_BIT_CAST 0
#endif

// In C++11 constexpr functions cannot return void nor contain more than one statement.
#if __cplusplus >= 201402L
    #define FIXED_POINT_CONSTEXPR14 constexpr
#else
    #define FIXED_POINT_CONSTEXPR14
#endif

// Multiplication rounds to the nearest value by default.
// Define FIXED_POINT_MULTIPLICATION_TRUNCATE to get the old (faster, less accurate) truncation.


// T - type for data storage
// TC - type used for calculating products and quotients (best is double-sized T)
// frac_bits - count of fraction bits (bits after point)
template<typename T, typename TC, unsigned frac_bits> class fixedpoint;


namespace fixedpoint_helpers {

    template<typename T>
    struct make_fast_int {
        using type = T;
        static_assert(std::numeric_limits<T>::is_integer, "T must be an integer type.");
    };

    template<typename T>
    struct make_least_int {
        using type = T;
        static_assert(std::numeric_limits<T>::is_integer, "T must be an integer type.");
    };

    #define __MAKE_INT_MAPPING(N, PREFIX)                                \
        template<>                                                       \
        struct make_##PREFIX##_int<std::int##N##_t> {                    \
            using type = std::int_##PREFIX##N##_t;                       \
        };                                                               \
        template<>                                                       \
        struct make_##PREFIX##_int<std::uint##N##_t> {                   \
            using type = std::uint_##PREFIX##N##_t;                      \
        };

    #define __MAKE_INT_TRAITS(PREFIX) \
        __MAKE_INT_MAPPING(8, PREFIX) \
        __MAKE_INT_MAPPING(16, PREFIX) \
        __MAKE_INT_MAPPING(32, PREFIX) \
        __MAKE_INT_MAPPING(64, PREFIX)

    __MAKE_INT_TRAITS(fast)
    __MAKE_INT_TRAITS(least)

    #undef __MAKE_INT_TRAITS
    #undef __MAKE_INT_MAPPING

    #ifndef FORCE_INLINE
    #define FORCE_INLINE __attribute__((always_inline)) inline
    #endif

    template<typename U>
    struct is_fixedpoint : std::false_type {};

    template<typename T, typename TC, unsigned frac_bits>
    struct is_fixedpoint<fixedpoint<T, TC, frac_bits>> : std::true_type {};

    template<typename T, int default_accuracy>
    struct static_accuracy {
        private:
            template<typename U> static constexpr typename std::enable_if<std::is_integral<U>::value, int>::type test(bool) {return 0;}
            template<typename U> static constexpr typename std::enable_if<std::is_floating_point<U>::value, int>::type test(int) {return default_accuracy;}
            template<typename U> static constexpr typename std::enable_if<is_fixedpoint<U>::value, int>::type test(long) {return U::fraction_bits;}
        public:
            static constexpr const int value = test<T>(0);
    };


    // Left shift done on the unsigned representation.
    // Shifting negative signed values left is UB before C++20, on the unsigned type it is well defined.
    template<typename T> FORCE_INLINE
    static constexpr T unsigned_shl(T x, unsigned n) noexcept {
        return (T)((typename std::make_unsigned<T>::type)x << n);
    }

    template<typename T, int value> FORCE_INLINE
    static constexpr typename std::enable_if<value == 0, T>::type static_signed_shl(T x) noexcept {
        return x;
    }

    template<typename T, int value> FORCE_INLINE
    static constexpr typename std::enable_if<(value < 0), T>::type static_signed_shl(T x) noexcept {
        return x >> (-value);
    }

    template<typename T, int value> FORCE_INLINE
    static constexpr typename std::enable_if<(value > 0), T>::type static_signed_shl(T x) noexcept {
        return unsigned_shl<T>(x, value);
    }


    #ifdef FIXED_POINT_MULTIPLICATION_TRUNCATE
    using multiplication_rounding = std::integral_constant<bool, false>;
    #else
    using multiplication_rounding = std::integral_constant<bool, true>;
    #endif

    // The same as static_signed_shl, but the right shift rounds to the nearest value (halves up).
    // (x >> s) + ((x >> (s-1)) & 1) cannot overflow, unlike (x + (1 << (s-1))) >> s.
    template<typename T, int value> FORCE_INLINE
    static constexpr typename std::enable_if<(value >= 0), T>::type static_signed_shl_round(T x) noexcept {
        return static_signed_shl<T, value>(x);
    }

    template<typename T, int value> FORCE_INLINE
    static constexpr typename std::enable_if<(value < 0), T>::type static_signed_shl_round(T x) noexcept {
        return multiplication_rounding::value ?
            (T)((x >> (-value)) + ((x >> (-value - 1)) & 1)) :
            (T)(x >> (-value));
    }


    #if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    using is_little_endian = std::integral_constant<bool, __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__>;
    #else
    using is_little_endian = std::integral_constant<bool, false>;
    #endif

    // Reading IEEE754 bits directly is used only with std::bit_cast (C++20).
    // Earlier standards would need union type punning, which is UB and cannot be constexpr.
    #if defined(FIXED_POINT_IEEE754_ALWAYS_MULTIPLICATE) || !FIXED_POINT_HAS_BIT_CAST
    template<typename F, int expected_size>
    struct ieee754_to_fraction_use_cheat : std::integral_constant<bool, false> {};
    #else
    template<typename F, int expected_size>
    struct ieee754_to_fraction_use_cheat : std::integral_constant<bool, std::numeric_limits<F>::is_iec559 && sizeof(F) == expected_size && is_little_endian::value> {};
    #endif

    #if FIXED_POINT_HAS_BIT_CAST
    // Converts IEEE754 number into fixed point buffer with `accuracy` fraction bits.
    // Rounds toward zero, the same as `x * 2^accuracy` converted to an integer.
    template<typename R, typename F, unsigned expected_size, unsigned fraction, unsigned exponents, int accuracy, typename int_buf = typename std::conditional<fraction <= 32, std::uint32_t, std::uint64_t>::type>
    static constexpr typename std::enable_if<ieee754_to_fraction_use_cheat<F, expected_size>::value, R>::type
    buf_from_ieee754_generic(F x) noexcept {
        using u_int_buf = typename std::make_unsigned<int_buf>::type;
        using u_result = typename std::make_unsigned<R>::type;
        // the mantissa is shifted in the larger of: IEEE754 bits type, result type
        using work_t = typename std::conditional<(sizeof(u_result) > sizeof(u_int_buf)), u_result, u_int_buf>::type;
        constexpr int work_bits = sizeof(work_t) * 8;
        constexpr u_int_buf frac_one = (u_int_buf)1 << fraction;
        constexpr u_int_buf frac_mask = frac_one - 1;
        constexpr int exp_bias = (1 << (exponents - 1)) - 1;

        const u_int_buf bits = std::bit_cast<u_int_buf>(x);
        const int exp_bits = (int)((bits >> fraction) & (((u_int_buf)1 << exponents) - 1));
        const work_t mantissa = (work_t)((bits & frac_mask) | (exp_bits ? frac_one : 0));
        // value = mantissa * 2^(exp - bias - fraction), denormals have exp = 1
        const int shift = (exp_bits ? exp_bits : 1) - exp_bias - (int)fraction + accuracy;
        const work_t z = (shift >= work_bits || shift <= -work_bits) ? (work_t)0 :
                         (shift >= 0) ? (work_t)(mantissa << shift) : (work_t)(mantissa >> (-shift));
        return (R)(((bits >> (fraction + exponents)) & 1) ? (work_t)(0 - z) : z);
    }
    #endif

    template<typename R, typename F, unsigned expected_size, unsigned fraction, unsigned exponents, int accuracy, typename int_buf = typename std::conditional<fraction <= 32, std::uint32_t, std::uint64_t>::type>
    static constexpr typename std::enable_if<!ieee754_to_fraction_use_cheat<F, expected_size>::value, R>::type
    buf_from_ieee754_generic(F x) noexcept {
        return x * ((R)1 << accuracy);
    }

    template<typename R, int accuracy>
    static constexpr R buf_from_ieee754(float x) noexcept {
        return buf_from_ieee754_generic<R, float, 4, 23, 8, accuracy, std::uint32_t>(x);
    }

    template<typename R, int accuracy>
    static constexpr R buf_from_ieee754(double x) noexcept {
        return buf_from_ieee754_generic<R, double, 8, 52, 11, accuracy, std::uint64_t>(x);
    }


    template<typename T, typename RESULT_TYPE, int offset=0> FORCE_INLINE
    static constexpr typename std::enable_if<std::is_floating_point<T>::value, RESULT_TYPE>::type
    make_buf(T x) noexcept {
        return buf_from_ieee754<RESULT_TYPE, offset>(x);
    }


    template<typename T, typename RESULT_TYPE, int offset=0> FORCE_INLINE
    static constexpr typename std::enable_if<is_fixedpoint<T>::value, RESULT_TYPE>::type
    make_buf(T x) noexcept {
        return static_signed_shl<RESULT_TYPE, offset - (int)T::fraction_bits>(x.getBuf());
    }


    template<typename T, typename RESULT_TYPE, int offset=0> FORCE_INLINE
    static constexpr typename std::enable_if<std::is_integral<T>::value && !std::is_same<T, bool>::value, RESULT_TYPE>::type
    make_buf(T x) noexcept {
        return static_signed_shl<RESULT_TYPE, offset>(x);
    }

    // make_buf with rounding to the nearest value when bits are dropped (used by multiplication)
    template<typename T, typename RESULT_TYPE, int offset=0> FORCE_INLINE
    static constexpr typename std::enable_if<is_fixedpoint<T>::value, RESULT_TYPE>::type
    make_buf_rounded(T x) noexcept {
        return static_signed_shl_round<RESULT_TYPE, offset - (int)T::fraction_bits>(x.getBuf());
    }

    template<typename T, typename RESULT_TYPE, int offset=0> FORCE_INLINE
    static constexpr typename std::enable_if<!is_fixedpoint<T>::value, RESULT_TYPE>::type
    make_buf_rounded(T x) noexcept {
        return make_buf<T, RESULT_TYPE, offset>(x);
    }


    template<typename T> FORCE_INLINE
    static constexpr typename std::enable_if<is_fixedpoint<T>::value, bool>::type
    is_negative(T x) noexcept {
        return x.isNeg();
    }

    template<typename T> FORCE_INLINE
    static constexpr typename std::enable_if<!is_fixedpoint<T>::value && std::is_signed<T>::value, bool>::type
    is_negative(T x) noexcept {
        return x < 0;
    }

    template<typename T> FORCE_INLINE
    static constexpr typename std::enable_if<!is_fixedpoint<T>::value && !std::is_signed<T>::value, bool>::type
    is_negative(T) noexcept {
        return false;
    }


    FORCE_INLINE
    static constexpr int max(int a, int b) noexcept {
        return (a > b) ? a : b;
    }

    FORCE_INLINE
    static constexpr int min(int a, int b) noexcept {
        return (a < b) ? a : b;
    }

    template<bool sign, typename U>
    struct set_sign : std::conditional<sign, typename std::make_signed<U>::type, typename std::make_unsigned<U>::type> {};


    using fixed_t = fixedpoint<std::make_signed<std::size_t>::type, fixedpoint_helpers::make_fast_int<typename std::make_signed<std::size_t>::type>::type, sizeof(std::size_t) * 4 - 1>;
    using ufixed_t = fixedpoint<std::make_unsigned<std::size_t>::type, fixedpoint_helpers::make_fast_int<typename std::make_unsigned<std::size_t>::type>::type, sizeof(std::size_t) * 4 - 1>;

    template<typename T, typename T2=void, typename DEFAULT_TYPE=fixed_t, typename std::enable_if<is_fixedpoint<DEFAULT_TYPE>::value, void>::type* = nullptr>
    struct as_fixed : std::conditional<is_fixedpoint<T>::value, T, typename std::conditional<is_fixedpoint<T2>::value, T2, DEFAULT_TYPE>::type>::type {};

    template<typename A, typename B>
    struct result_type {
        constexpr const static bool is_signed = std::is_signed<A>::value || std::is_signed<B>::value;
        using a_fixed = as_fixed<A, B, fixed_t>;
        using b_fixed = as_fixed<B, A, fixed_t>;
        using larger_base_type = typename set_sign<is_signed, typename std::conditional<(sizeof(typename a_fixed::BUF_TYPE) > sizeof(typename b_fixed::BUF_TYPE)), typename a_fixed::BUF_TYPE, typename b_fixed::BUF_TYPE>::type>::type;
        using larger_operational_type = typename set_sign<is_signed, typename std::conditional<(sizeof(typename a_fixed::CALCULATE_TYPE) > sizeof(typename b_fixed::CALCULATE_TYPE)), typename a_fixed::CALCULATE_TYPE, typename b_fixed::CALCULATE_TYPE>::type>::type;
        using type = fixedpoint<larger_base_type, larger_operational_type, max(a_fixed::fraction_bits, b_fixed::fraction_bits)>;
    };


    template<typename BASE, typename ARG>
    struct result_type_base {
        constexpr const static bool is_signed = std::is_signed<BASE>::value || std::is_signed<ARG>::value;
        using base_fixed = as_fixed<BASE, ARG, fixed_t>;
        using arg_fixed = as_fixed<ARG, BASE, fixed_t>;
        using larger_operational_type = typename set_sign<is_signed, typename std::conditional<(sizeof(typename base_fixed::CALCULATE_TYPE) > sizeof(typename arg_fixed::CALCULATE_TYPE)), typename base_fixed::CALCULATE_TYPE, typename arg_fixed::CALCULATE_TYPE>::type>::type;
        using type = fixedpoint<typename base_fixed::BUF_TYPE, larger_operational_type, base_fixed::fraction_bits>;
    };

    template<typename T, T value, T ap, T bp>
    struct value_splitter_a_floor {
        constexpr const static T a_value = value * ap / (ap + bp);
        constexpr const static T b_value = value - a_value;
    };

    template<typename T, T value, T ap, T bp>
    struct value_splitter_b_floor {
        using a_floor_inv = value_splitter_a_floor<T, value, bp, ap>;
        constexpr const static T a_value = a_floor_inv::b_value;
        constexpr const static T b_value = a_floor_inv::a_value;
    };

    template<typename T, T value, T ap, T bp>
    struct value_splitter : std::conditional<((ap + bp) > (value * ap) % (ap + bp) * 2), value_splitter_a_floor<T, value, ap, bp>, value_splitter_b_floor<T, value, ap, bp>>::type {};


    template<typename A, typename B, typename C = typename fixedpoint_helpers::result_type<A, B>::type, typename std::enable_if<is_fixedpoint<C>::value, void*>::type = nullptr>
    struct fixed_operations {

        template<typename U> FORCE_INLINE constexpr static typename C::BUF_TYPE make_c_buf(const U x) noexcept {
            return make_buf<U, typename C::BUF_TYPE, C::fraction_bits>(x);
        }

        FORCE_INLINE
        constexpr static C add(const A a, const B b) noexcept {
            return C::buf_cast(make_c_buf<A>(a) + make_c_buf<B>(b));
        }

        FORCE_INLINE
        constexpr static C sub(const A a, const B b) noexcept {
            return C::buf_cast(make_c_buf<A>(a) - make_c_buf<B>(b));
        }

        #define FIXED_OPERATIONS_OPERATOR_MAKER(name, operator)            \
        FORCE_INLINE                                                       \
        constexpr static bool name(const A a, const B b) noexcept {        \
            return make_c_buf<A>(a) operator make_c_buf<B>(b);             \
        }

        FIXED_OPERATIONS_OPERATOR_MAKER(eq, ==)
        FIXED_OPERATIONS_OPERATOR_MAKER(neq, !=)
        FIXED_OPERATIONS_OPERATOR_MAKER(lss, <)
        FIXED_OPERATIONS_OPERATOR_MAKER(leq, <=)
        FIXED_OPERATIONS_OPERATOR_MAKER(gtr, >)
        FIXED_OPERATIONS_OPERATOR_MAKER(geq, >=)

        #undef FIXED_OPERATIONS_OPERATOR_MAKER

        constexpr const static int a_acc = static_accuracy<A, C::fraction_bits>::value;
        constexpr const static int b_acc = static_accuracy<B, C::fraction_bits>::value;
        constexpr const static int c_acc = C::fraction_bits;

        constexpr const static int mul_raw_accuracy = a_acc + b_acc;
        constexpr const static int mul_accuracy_decrease = mul_raw_accuracy - c_acc;
        constexpr const static int mul_max_result_decrease = (sizeof(typename C::CALCULATE_TYPE) - sizeof(typename C::BUF_TYPE)) * 8;
        constexpr const static int mul_c_decrease = min(mul_max_result_decrease, mul_accuracy_decrease);
        constexpr const static int mul_ab_decrease = mul_accuracy_decrease - mul_c_decrease;
        constexpr const static int mul_a_decrease = value_splitter<int, mul_ab_decrease, a_acc, b_acc>::a_value;
        constexpr const static int mul_b_decrease = value_splitter<int, mul_ab_decrease, a_acc, b_acc>::b_value;

        using multiple_operational_type = typename std::conditional<mul_accuracy_decrease == 0, typename C::BUF_TYPE, typename C::CALCULATE_TYPE>::type;

        FORCE_INLINE
        constexpr static C multiple(const A a, const B b) noexcept {
            return C::buf_cast(static_signed_shl_round<multiple_operational_type, -mul_c_decrease>(
                make_buf_rounded<A, multiple_operational_type, a_acc - mul_a_decrease>(a) *
                make_buf_rounded<B, multiple_operational_type, b_acc - mul_b_decrease>(b)));
        }


        constexpr const static int div_raw_accuracy = a_acc - b_acc;
        constexpr const static int div_accuracy_increase = c_acc - div_raw_accuracy;
        constexpr const static int div_max_a_increase = max(0, ((int)sizeof(typename C::CALCULATE_TYPE) - (int)sizeof(typename as_fixed<C>::BUF_TYPE)) * 8);
        constexpr const static int div_a_increase = min(max(div_max_a_increase, c_acc - a_acc), div_accuracy_increase);
        constexpr const static int div_bc_change = div_accuracy_increase - div_a_increase;
        constexpr const static int div_b_decrease = value_splitter_a_floor<int, div_bc_change, b_acc, c_acc>::a_value;
        constexpr const static int div_c_increase = value_splitter_a_floor<int, div_bc_change, b_acc, c_acc>::b_value;

        using division_operational_type = typename std::conditional<div_a_increase == 0 && div_c_increase == 0, typename C::BUF_TYPE, typename C::CALCULATE_TYPE>::type;

        // Division by zero (also by a divisor which became zero after dropping its lower bits)
        // saturates: returns max() or lowest() depending on the sign of the dividend.
        FORCE_INLINE
        constexpr static C divide_buf(const A a, const typename C::BUF_TYPE divisor) noexcept {
            return (divisor) ?
                C::buf_cast(static_signed_shl<division_operational_type, div_c_increase>(make_buf<A, division_operational_type, a_acc + div_a_increase>(a) / divisor)) :
                (is_negative<A>(a) ? std::numeric_limits<C>::lowest() : std::numeric_limits<C>::max());
        }

        FORCE_INLINE
        constexpr static C divide(const A a, const B b) noexcept {
            return divide_buf(a, make_buf<B, typename C::BUF_TYPE, b_acc - div_b_decrease>(b));
        }


        // Modulo by zero returns the dividend (x mod 0 = x).
        FORCE_INLINE
        constexpr static C modulo_buf(const typename C::BUF_TYPE dividend, const typename C::BUF_TYPE divisor) noexcept {
            return C::buf_cast(divisor ? (typename C::BUF_TYPE)(dividend % divisor) : dividend);
        }

        FORCE_INLINE
        constexpr static C modulo(const A a, const B b) noexcept {
            return modulo_buf(make_buf<A, typename C::BUF_TYPE, c_acc>(a), make_buf<B, typename C::BUF_TYPE, c_acc>(b));
        }

    };


}


#define FIXED_POINT_BOOL_TEMPLATE template<typename B, typename std::enable_if<std::is_same<B, bool>::value, B>::type* = nullptr>
#define FIXED_POINT_INTEGER_TEMPLATE template<typename I, typename std::enable_if<std::is_integral<I>::value && !std::is_same<I, bool>::value, I>::type* = nullptr>
#define FIXED_POINT_FLOAT_TEMPLATE template<typename FP, typename std::enable_if<std::is_floating_point<FP>::value, FP>::type* = nullptr>


template<typename T, typename TC=typename fixedpoint_helpers::make_fast_int<T>::type, unsigned frac_bits=sizeof(T)*4-1>
class fixedpoint {

    public:

        using BUF_TYPE = T;
        using CALCULATE_TYPE = TC;
        constexpr static const unsigned fraction_bits = frac_bits;

        template<typename N, typename std::enable_if<std::is_floating_point<N>::value || fixedpoint_helpers::is_fixedpoint<N>::value || (std::is_integral<N>::value && !std::is_same<bool, N>::value), N>::type* = nullptr>
        constexpr fixedpoint(const N value) noexcept : buf(fixedpoint_helpers::make_buf<N, T, frac_bits>(value)) {}

        constexpr fixedpoint() noexcept : buf(0) {}

        constexpr fixedpoint(const fixedpoint& another) noexcept = default;

        constexpr fixedpoint(fixedpoint&& another) noexcept = default;

        ~fixedpoint() noexcept = default;

        template<typename T2, typename TC2>
        constexpr fixedpoint(const fixedpoint<T2, TC2, frac_bits>& another) noexcept
            : buf(another.buf) {}

        template<typename T2, typename TC2, unsigned frac_bits2>
        constexpr fixedpoint(const fixedpoint<T2, TC2, frac_bits2>& another) noexcept
            : buf((frac_bits > frac_bits2) ? fixedpoint_helpers::unsigned_shl<T>((T)another.buf, frac_bits - frac_bits2) : (T)(another.buf >> (frac_bits2 - frac_bits))) {}

        static fixedpoint from_float(float x) {
            return fixedpoint(fixedpoint_helpers::buf_from_ieee754<BUF_TYPE, frac_bits>(x), true);
        }

        static fixedpoint from_double(double x) {
            return fixedpoint(fixedpoint_helpers::buf_from_ieee754<BUF_TYPE, frac_bits>(x), true);
        }

        static fixedpoint from_ieee754(float x) {
            return from_float(x);
        }

        static fixedpoint from_ieee754(double x) {
            return from_double(x);
        }

        FIXED_POINT_FLOAT_TEMPLATE
        static fixedpoint from_ieee754_stable(FP x) {
            // (T)1 - `1 << frac_bits` on int overflows for frac_bits >= 31 (e.g. fixed64)
            return fixedpoint((T)(x * (FP)((T)1 << frac_bits)), true);
        }

        static fixedpoint from_float_stable(float x) {
            return from_ieee754_stable<float>(x);
        }

        static fixedpoint from_double_stable(double x) {
            return from_ieee754_stable<double>(x);
        }


        FORCE_INLINE
        constexpr static fixedpoint buf_cast(const T buf) noexcept {
            return fixedpoint(buf, true);
        }

        FORCE_INLINE
        constexpr static fixedpoint fraction(const T& counter, const T& denimonator) noexcept {
            return  fixedpoint(fixedpoint_helpers::unsigned_shl<T>(counter, frac_bits) / denimonator, true);
        }


        FIXED_POINT_INTEGER_TEMPLATE FORCE_INLINE
        constexpr friend fixedpoint operator<<(const fixedpoint first, const I second) noexcept {
            return fixedpoint(fixedpoint_helpers::unsigned_shl<T>(first.buf, second), true);
        }

        FIXED_POINT_INTEGER_TEMPLATE FORCE_INLINE
        constexpr friend fixedpoint operator>>(const fixedpoint first, const I second) noexcept {
            return fixedpoint(first.buf >> second, true);
        }


        fixedpoint& operator=(const fixedpoint&) = default;

        fixedpoint& operator=(fixedpoint&& other) = default;


        FIXED_POINT_INTEGER_TEMPLATE FORCE_INLINE
        void operator<<=(const I another) noexcept {
            buf = fixedpoint_helpers::unsigned_shl<T>(buf, another);
        }

        FIXED_POINT_INTEGER_TEMPLATE FORCE_INLINE
        void operator>>=(const I another) noexcept {
            buf >>= another;
        }

        constexpr fixedpoint operator+() const noexcept {
            return fixedpoint(buf, true);
        }

        constexpr fixedpoint operator-() const noexcept {
            return fixedpoint(-buf, true);
        }

        FIXED_POINT_FLOAT_TEMPLATE
        constexpr operator FP() const noexcept {
            return (FP)buf * (((FP)1) / ((FP)((T)1 << frac_bits)));
        }

        FIXED_POINT_INTEGER_TEMPLATE FORCE_INLINE
        constexpr operator I() const noexcept {
            return buf >> frac_bits;
        }

        FIXED_POINT_BOOL_TEMPLATE FORCE_INLINE
        constexpr operator B() const noexcept {
            return (B)buf;
        }

        FORCE_INLINE
        constexpr T getBuf() const noexcept {
            return buf;
        }

        FORCE_INLINE
        constexpr bool isNeg() const noexcept {
            return buf < 0;
        }

        FORCE_INLINE
        constexpr bool isPos() const noexcept {
            return buf > 0;
        }

        FORCE_INLINE
        constexpr bool isZero() const noexcept {
            return buf == 0;
        }

        FORCE_INLINE
        constexpr bool isNotZero() const noexcept {
            return buf != 0;
        }

        FORCE_INLINE
        constexpr T getfrac() const noexcept {
            return buf & (((T)1 << frac_bits) - 1);
        }

        FORCE_INLINE // always returns the positive value / -1.25 -> 0.75
        constexpr fixedpoint fmod1() const noexcept {
            return buf_cast(getfrac());
        }

        unsigned toCharBuf(char* buffer, unsigned char base=10, unsigned max_frac_digits=(unsigned)(-1)) const {
            char* wbuf = buffer;
            T tmpBuf = buf;
            if (std::is_signed<T>::value && tmpBuf == std::numeric_limits<T>::min()) {
                    *(wbuf++) = '-';
                    *(wbuf++) = 'i';
                    *(wbuf++) = 'n';
                    *(wbuf++) = 'f';
                    *wbuf = 0;
                    return wbuf - buffer;
                }
            if (tmpBuf < 0) {
                *(wbuf++) = '-';
                tmpBuf = -tmpBuf;
            }
            T intPart = tmpBuf >> frac_bits;
            T fracPart = tmpBuf - (intPart << frac_bits);
            // digits are written in reverse order, then swapped
            // (the pointer must not point before the buffer - it is UB)
            char* swapStart = wbuf;
            do {
                *(wbuf++) = num2chr(intPart % base);
                intPart /= base;
            } while (intPart > 0);
            char* swapEnd = wbuf;
            while (swapStart < --swapEnd) {
                const char tmp = *swapStart;
                *(swapStart++) = *swapEnd;
                *swapEnd = tmp;
            }
            if (fracPart) {
                *(wbuf++) = '.';
                // frac_bits digits are enough for any base (the exact value for even bases)
                std::uint64_t frac = (std::uint64_t)fracPart;
                unsigned digits_left = (max_frac_digits < frac_bits) ? max_frac_digits : frac_bits;
                while (frac && digits_left--)
                    *(wbuf++) = num2chr(next_fraction_digit(frac, base));
            }
            *wbuf = 0;
            return wbuf - buffer;
        }

        // Parses [+-]digits[.digits] in the given base (2 - 36).
        // All fraction digits are used and the fraction is rounded to the nearest value,
        // so fromCharBuf(toCharBuf(x, base), base) == x.
        // If size is given: on input it limits the number of characters to read,
        // on output it contains the number of characters that were read.
        static fixedpoint fromCharBuf(const char* buffer, unsigned char base=10, unsigned* size=NULL) {
            fixedpoint result = 0;
            unsigned position = 0;
            const unsigned max_size = size ? *size : (unsigned)(-1);
            const bool minus = max_size > 0 && buffer[0] == '-';
            if (max_size > 0 && (buffer[0] == '-' || buffer[0] == '+')) position++;
            // negative numbers are accumulated as negative, so lowest() can be parsed too
            for (; position < max_size && buffer[position]; position++) {
                const unsigned num = chr2num(buffer[position]);
                if (num >= base) break;
                result *= base;
                if (minus) result -= num;
                else result += num;
            }
            if (position < max_size && buffer[position] == '.') {
                const unsigned frac_start = ++position;
                while (position < max_size && buffer[position] && chr2num(buffer[position]) < base) position++;
                const fixedpoint frac = buf_cast(fraction_from_digits(buffer + frac_start, position - frac_start, base));
                if (minus) result -= frac;
                else result += frac;
            }
            if (size) *size = position;
            return result;
        }

        // each bit (the lowest base) + sign + point + zero-char + padding
        using stream_buf_size = std::integral_constant<unsigned, sizeof(T)*8+4>;

        template<class string_type>
        string_type toString(unsigned char base=10, unsigned max_frac_digits=(unsigned)(-1)) const {
            char buf[stream_buf_size::value];
            toCharBuf(buf, base, max_frac_digits);
            return string_type((const char*)buf);
        }

        template<class string_type>
        static fixedpoint fromString(const string_type& str, unsigned char base=10, unsigned* size=NULL) {
            return fixedpoint::fromCharBuf(str.c_str(), base, size);
        }

        template<class Stream>
        friend Stream& operator << (Stream& stream, const fixedpoint fp) {
            char buf[stream_buf_size::value];
            fp.toCharBuf(buf);
            stream << buf;
            return stream;
        }

        template<class Stream>
        friend Stream& operator >> (Stream& stream, fixedpoint& fp) {
            char buf[stream_buf_size::value];
            unsigned position = 0;
            char peeked = stream.peek();
            if (peeked == '-' || peeked == '+') buf[position++] = stream.get();
            while (1) {
                peeked = stream.peek();
                if (peeked >= '0' && peeked <= '9')
                    buf[position++] = stream.get();
                else break;
            }
            if (stream.peek() == '.') {
                buf[position++] = stream.get();
                while (1) {
                    peeked = stream.peek();
                    if (peeked >= '0' && peeked <= '9')
                        buf[position++] = stream.get();
                    else break;
                }
            }
            buf[position++] = 0;
            fp = fixedpoint::fromCharBuf(buf);
            return stream;
        }

        friend struct std::numeric_limits<fixedpoint<T, TC, frac_bits>>;

        template<typename T2, typename TC2, unsigned frac_bits2>
        friend class fixedpoint;

        static_assert(std::is_arithmetic<T>::value, "Type for the buf must be arithmetic.");
        static_assert(std::is_arithmetic<TC>::value, "Type helper for multiplication must be arithmetic.");
        static_assert(std::numeric_limits<T>::radix == 2, "Type for the buf must be binary (radix == 2).");
        static_assert(std::numeric_limits<TC>::radix == 2, "Type helper for multiplication must be binary (radix == 2).");
        static_assert(std::numeric_limits<T>::is_integer, "Type for the buf must be an integer type.");
        static_assert(std::numeric_limits<TC>::is_integer, "Type for multiplication must be an integer type.");
        static_assert(std::is_signed<T>::value == std::is_signed<TC>::value, "T and TC must be both signed or unsigned.");
        static_assert(sizeof(T) * 8 - std::is_signed<T>::value > frac_bits, "There must be less fraction bits than number of bits in the buf type.");
        static_assert(sizeof(T) <= sizeof(TC), "Type for multiplication must be equal or greater than buf type.");

        #undef FIXED_POINT_BOOL_TEMPLATE
        #undef FIXED_POINT_INTEGER_TEMPLATE
        #undef FIXED_POINT_FLOAT_TEMPLATE

    private:
        T buf;

        constexpr fixedpoint(const T new_buf, bool) noexcept : buf(new_buf) {}

        // Multiplies the fraction (frac_bits fraction bits) by base,
        // returns the integer part (next digit) and keeps the fraction part in frac.
        template<bool fits = (frac_bits + 6 <= 64)>
        static typename std::enable_if<fits, unsigned>::type next_fraction_digit(std::uint64_t& frac, unsigned base) noexcept {
            const std::uint64_t v = frac * base;
            frac = v & (((std::uint64_t)1 << frac_bits) - 1);
            return (unsigned)(v >> frac_bits);
        }

        // The same for frac_bits > 58 - the product is split, so it does not overflow
        template<bool fits = (frac_bits + 6 <= 64)>
        static typename std::enable_if<!fits, unsigned>::type next_fraction_digit(std::uint64_t& frac, unsigned base) noexcept {
            const std::uint64_t mask = ((std::uint64_t)1 << frac_bits) - 1;
            const std::uint64_t hi = (frac >> 8) * base;
            const std::uint64_t lo = ((hi & (mask >> 8)) << 8) + (frac & 0xFF) * base;
            frac = lo & mask;
            return (unsigned)((hi >> (frac_bits - 8)) + (lo >> frac_bits));
        }

        // Value of fraction digits (0.d0 d1 d2 ... in the given base) as a buffer with frac_bits fraction bits.
        // Horner's scheme from the last digit: f = (d0 + (d1 + (d2 + ...) / base) / base) / base,
        // calculated with W = frac_bits + guard bits and rounded at the end.
        // (d * 2^W + acc) / base = d * Q + (d * R + acc) / base, where 2^W = Q * base + R,
        // so nothing overflows for W < bits of work_t.
        static T fraction_from_digits(const char* digits, unsigned count, unsigned char base) noexcept {
            // 32 bits are enough when they leave at least 8 guard bits
            using work_t = typename std::conditional<(frac_bits + 8 < 32), std::uint32_t, std::uint64_t>::type;
            constexpr unsigned work_max = sizeof(work_t) * 8 - 1;
            constexpr unsigned work_frac = (frac_bits + 16 < work_max) ? (frac_bits + 16) : work_max;
            constexpr unsigned drop = work_frac - frac_bits;
            const work_t q = ((work_t)1 << work_frac) / base;
            const work_t r = ((work_t)1 << work_frac) % base;
            work_t acc = 0;
            for (unsigned i = count; i-- > 0;) {
                const work_t d = chr2num(digits[i]);
                acc = d * q + (d * r + acc) / base;
            }
            return (T)((acc + (((work_t)1 << drop) >> 1)) >> drop);
        }

        FORCE_INLINE
        static constexpr unsigned char num2chr(unsigned char num) noexcept {
            return (num <= 9) ? ('0' + num) : (('a' - 10) + num);
        }

        FORCE_INLINE
        static constexpr unsigned char chr2num(unsigned char chr) noexcept {
            return (chr <= '9') ? (chr - '0') : (chr >= 'a') ? (chr - ('a' - 10)) : (chr - ('A' - 10));
        }

};


#define FIXED_POINT_OPERATOR_PREFIX \
    template<typename A, typename B, typename std::enable_if<fixedpoint_helpers::is_fixedpoint<A>::value || fixedpoint_helpers::is_fixedpoint<B>::value, void*>::type = nullptr> \
    FORCE_INLINE constexpr typename fixedpoint_helpers::result_type<A, B>::type

FIXED_POINT_OPERATOR_PREFIX operator+(const A a, const B b) noexcept {
    return fixedpoint_helpers::fixed_operations<A, B, typename fixedpoint_helpers::result_type<A, B>::type>::add(a, b);
}

FIXED_POINT_OPERATOR_PREFIX operator-(const A a, const B b) noexcept {
    return fixedpoint_helpers::fixed_operations<A, B, typename fixedpoint_helpers::result_type<A, B>::type>::sub(a, b);
}

FIXED_POINT_OPERATOR_PREFIX operator*(const A a, const B b) noexcept {
    return fixedpoint_helpers::fixed_operations<A, B, typename fixedpoint_helpers::result_type<A, B>::type>::multiple(a, b);
}

FIXED_POINT_OPERATOR_PREFIX operator/(const A a, const B b) noexcept {
    return fixedpoint_helpers::fixed_operations<A, B, typename fixedpoint_helpers::result_type<A, B>::type>::divide(a, b);
}

FIXED_POINT_OPERATOR_PREFIX operator%(const A a, const B b) noexcept {
    return fixedpoint_helpers::fixed_operations<A, B, typename fixedpoint_helpers::result_type<A, B>::type>::modulo(a, b);
}


#define FIXED_POINT_OPERATOR_MAKER(oper, name)                                                                                                                                  \
template<typename A, typename B, typename std::enable_if<fixedpoint_helpers::is_fixedpoint<A>::value || fixedpoint_helpers::is_fixedpoint<B>::value, void*>::type = nullptr>    \
FORCE_INLINE constexpr bool operator oper(const A a, const B b) noexcept {                                                                                                      \
    return fixedpoint_helpers::fixed_operations<A, B, typename fixedpoint_helpers::result_type<A, B>::type>::name(a, b);                                                        \
}

FIXED_POINT_OPERATOR_MAKER(==, eq)
FIXED_POINT_OPERATOR_MAKER(!=, neq)
FIXED_POINT_OPERATOR_MAKER(<=, leq)
FIXED_POINT_OPERATOR_MAKER(>=, geq)
FIXED_POINT_OPERATOR_MAKER(<, lss)
FIXED_POINT_OPERATOR_MAKER(>, gtr)
#undef FIXED_POINT_OPERATOR_MAKER

#undef FIXED_POINT_OPERATOR_PREFIX
#define FIXED_POINT_OPERATOR_PREFIX \
    template<typename A, typename B, typename std::enable_if<fixedpoint_helpers::is_fixedpoint<A>::value, void*>::type = nullptr> \
    FORCE_INLINE FIXED_POINT_CONSTEXPR14 void

FIXED_POINT_OPERATOR_PREFIX operator+=(A& a, const B b) noexcept {
    a = fixedpoint_helpers::fixed_operations<A, B, typename fixedpoint_helpers::result_type_base<A, B>::type>::add(a, b);
}

FIXED_POINT_OPERATOR_PREFIX operator-=(A& a, const B b) noexcept {
    a = fixedpoint_helpers::fixed_operations<A, B, typename fixedpoint_helpers::result_type_base<A, B>::type>::sub(a, b);
}

FIXED_POINT_OPERATOR_PREFIX operator*=(A& a, const B b) noexcept {
    a = fixedpoint_helpers::fixed_operations<A, B, typename fixedpoint_helpers::result_type_base<A, B>::type>::multiple(a, b);
}

FIXED_POINT_OPERATOR_PREFIX operator/=(A& a, const B b) noexcept {
    a = fixedpoint_helpers::fixed_operations<A, B, typename fixedpoint_helpers::result_type_base<A, B>::type>::divide(a, b);
}

FIXED_POINT_OPERATOR_PREFIX operator%=(A& a, const B b) noexcept {
    a = fixedpoint_helpers::fixed_operations<A, B, typename fixedpoint_helpers::result_type_base<A, B>::type>::modulo(a, b);
}

#undef FIXED_POINT_OPERATOR_PREFIX


namespace std {

    template<typename T, typename TC, unsigned frac_bits>
    constexpr T floor(const fixedpoint<T, TC, frac_bits> x) noexcept {
        return x.getBuf() >> frac_bits;
    }

    template<typename T, typename TC, unsigned frac_bits>
    constexpr T ceil(const fixedpoint<T, TC, frac_bits> x) noexcept {
        return (x.getBuf() >> frac_bits) + !!x.getfrac();
    }

    template<typename T, typename TC, unsigned frac_bits>
    constexpr T round(const fixedpoint<T, TC, frac_bits> x) noexcept {
        return (x.getBuf() >> frac_bits) + (x.getfrac() >> (frac_bits-1));
    }

    template<typename T, typename TC, unsigned frac_bits>
    constexpr fixedpoint<T, TC, frac_bits> abs(const fixedpoint<T, TC, frac_bits> x) noexcept {
        return x.isNeg() ? -x : x;
    }

    template<typename T, typename TC, unsigned frac_bits>
    constexpr fixedpoint<T, TC, frac_bits> sign(const fixedpoint<T, TC, frac_bits> x) noexcept {
        return x.getBuf() ? (x.isNeg() ? -1 : 1) : 0;
    }

    template<typename T, typename TC, unsigned frac_bits>
    struct hash<fixedpoint<T, TC, frac_bits>> {

        std::size_t operator()(const fixedpoint<T, TC, frac_bits>& fp) const noexcept {
            std::size_t buf = hash_t(fp.getBuf()) ^ ((frac_bits - 1) * (sizeof(T)-1));
            return buf + (buf << frac_bits) + (buf >> frac_bits);
        }

        std::hash<T> hash_t;
    };

    template<typename T, typename TC, unsigned frac_bits>
    struct is_arithmetic<fixedpoint<T, TC, frac_bits>> : public std::true_type {};

    template<typename T, typename TC, unsigned frac_bits>
    struct is_scalar<fixedpoint<T, TC, frac_bits>> : public std::true_type {};

    template<typename T, typename TC, unsigned frac_bits>
    struct is_object<fixedpoint<T, TC, frac_bits>> : public std::true_type {};

    template<typename T, typename TC, unsigned frac_bits>
    struct is_signed<fixedpoint<T, TC, frac_bits>> : public std::is_signed<T> {};

    template<typename T, typename TC, unsigned frac_bits>
    struct is_unsigned<fixedpoint<T, TC, frac_bits>> : public std::is_unsigned<T> {};

    template<typename T, typename TC, unsigned frac_bits>
    struct make_signed<fixedpoint<T, TC, frac_bits>> {
        using type = fixedpoint<typename make_signed<T>::type, typename make_signed<TC>::type, frac_bits>;
    };

    template<typename T, typename TC, unsigned frac_bits>
    struct make_unsigned<fixedpoint<T, TC, frac_bits>> {
        using type = fixedpoint<typename make_unsigned<T>::type, typename make_unsigned<TC>::type, frac_bits>;
    };

    template<typename T, typename TC, unsigned frac_bits>
    struct numeric_limits<fixedpoint<T, TC, frac_bits>> {

        using numeric_limits_t = numeric_limits<T>;
        using fp = fixedpoint<T, TC, frac_bits>;

        static constexpr const auto is_specialized = true;
        static constexpr const auto is_signed = (bool)std::is_signed<T>::value;
        static constexpr const auto is_integer = false;
        static constexpr const auto is_exact = numeric_limits_t::is_exact;
        static constexpr const auto has_infinity = numeric_limits_t::has_infinity;
        static constexpr const auto has_quiet_NaN = numeric_limits_t::has_quiet_NaN;
        static constexpr const auto has_denorm = std::denorm_absent;
        static constexpr const auto has_denorm_loss = false;
        static constexpr const auto round_style = numeric_limits_t::round_style;
        static constexpr const auto is_iec559 = false;
        static constexpr const auto digits = numeric_limits_t::digits;
        static constexpr const auto digits10 = numeric_limits_t::digits10;
        static constexpr const auto radix = 2;
        static constexpr const auto min_exponent = 0;
        static constexpr const auto min_exponent10 = 0;
        static constexpr const auto max_exponent = 0;
        static constexpr const auto max_exponent10 = 0;
        static constexpr const auto traps = numeric_limits_t::traps;
        static constexpr const auto tinyness_before = numeric_limits_t::tinyness_before;

        static constexpr fp min() noexcept {
            return fp(1, true);
        }

        static constexpr fp lowest() noexcept {
            return fp(numeric_limits_t::lowest(), true);
        }

        static constexpr fp max() noexcept {
            return fp(numeric_limits_t::max(), true);
        }

        static constexpr fp epsilon() noexcept {
            return fp(1, true);
        }

        static constexpr fp infinity() noexcept {
            return fp(numeric_limits_t::infinity(), true);
        }

        static constexpr fp quiet_NaN() noexcept {
            return fp(numeric_limits_t::quiet_NaN(), true);
        }

        static constexpr fp signaling_NaN() noexcept {
            return fp(numeric_limits_t::signaling_NaN(), true);
        }

        static constexpr fp denorm_min() noexcept {
            return fp(1, true);
        }

        using float_round_style = std::float_round_style;
        using float_denorm_style = std::float_denorm_style;

    };

}

// standard types
using fixed8 = fixedpoint<std::int8_t>;
using fixed16 = fixedpoint<std::int16_t>;
using fixed32 = fixedpoint<std::int32_t>;
using fixed64 = fixedpoint<std::int64_t>;

using ufixed8 = fixedpoint<std::uint8_t>;
using ufixed16 = fixedpoint<std::uint16_t>;
using ufixed32 = fixedpoint<std::uint32_t>;
using ufixed64 = fixedpoint<std::uint64_t>;

// accurate types - multiplication with larger int - if it is possible
using fixed8_a = fixedpoint<std::int8_t, fixedpoint_helpers::make_fast_int<std::int16_t>::type>;
using fixed16_a = fixedpoint<std::int16_t, fixedpoint_helpers::make_fast_int<std::int32_t>::type>;
using fixed32_a = fixedpoint<std::int32_t, fixedpoint_helpers::make_fast_int<std::int64_t>::type>;
using fixed64_a = fixed64;

using ufixed8_a = fixedpoint<std::uint8_t, fixedpoint_helpers::make_fast_int<std::uint16_t>::type>;
using ufixed16_a = fixedpoint<std::uint16_t, fixedpoint_helpers::make_fast_int<std::uint32_t>::type>;
using ufixed32_a = fixedpoint<std::uint32_t, fixedpoint_helpers::make_fast_int<std::uint64_t>::type>;
using ufixed64_a = ufixed64;

// simple types - multiplication with the same size of int
using fixed8_s = fixedpoint<std::int8_t, std::int8_t>;
using fixed16_s = fixedpoint<std::int16_t, std::int16_t>;
using fixed32_s = fixedpoint<std::int32_t, std::int32_t>;
using fixed64_s = fixedpoint<std::int64_t, std::int64_t>;

using ufixed8_s = fixedpoint<std::uint8_t, std::uint8_t>;
using ufixed16_s = fixedpoint<std::uint16_t, std::uint16_t>;
using ufixed32_s = fixedpoint<std::uint32_t, std::uint32_t>;
using ufixed64_s = fixedpoint<std::uint64_t, std::uint64_t>;

// other types
using fixed_t = fixedpoint_helpers::fixed_t;
using ufixed_t = fixedpoint_helpers::ufixed_t;


#endif
