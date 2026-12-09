/**
 * @file
 * @brief Provides string classes that behave the same on PC hosts and
 *        microcontrollers: string_view, string, FixedString and
 *        DynamicString.
 *
 * - string_view refers to characters it doesn't own.
 * - FixedString holds up to N characters inside the object and never uses
 *   the heap. Use it on microcontrollers and in the main loop.
 * - DynamicString holds text on the heap and grows as needed. Use it on PC
 *   hosts, or on microcontrollers only during setup.
 * - string is their common base: take a `string &` to accept either.
 *
 * The to_string() functions convert numbers and characters to a string.
 *
 * These names are in the global namespace, so they clash with the standard
 * ones if you write `using namespace std;`.
 *
 * Where the standard `<string>` header is available, the header defines
 * `HAS_STL_STRING`, and string_view and string can be created from and
 * converted to std::string. (`HAS_STL_STRING_VIEW` is likewise defined when
 * `<string_view>` is available.) On Arduino, string can also be created from
 * and converted to Arduino's `String`.
 */
#pragma once
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "opx/shared/core/Config.h"
#include "opx/shared/utils/Logger.h"

// 1. Conditionally include PC/C++20 headers
#ifndef OPX_FRAMEWORK_ARDUINO
#include <iostream>
#endif

#if __cplusplus >= 202002L
#include <compare>
#endif

// 2. STL string checks
#if defined(__has_include)
#  if __has_include(<string>)
#    include <string>
#    define HAS_STL_STRING
#  endif
#  if __has_include(<string_view>)
#    include <string_view>
#    define HAS_STL_STRING_VIEW
#  endif
#endif

// 3. Arduino Checks
#if defined(OPX_FRAMEWORK_ARDUINO)
#include <Arduino.h>
#endif

/**
 * @brief Refers to a run of characters without owning or copying them.
 *
 * Works like the standard std::string_view, but is available on every
 * platform OmniPlexus supports. It holds only a pointer and a length: the
 * characters don't need a terminating null, and they must stay valid for as
 * long as the view is used. ValueSource::unpackString() returns one, and
 * string and its subclasses are string_views of their own buffers, so all
 * the read-only functions below work on them too.
 *
 * Comparisons compare the bytes (as `memcmp` does), and a view that is a
 * prefix of another sorts first. Search functions return a position counted
 * from 0, or -1 if nothing is found.
 *
 * @keywords non-owning, read-only, substring, std::string_view
 */
class string_view { 
protected:
    /// The first character; not owned by the view.
    const char* m_data; 
    /// The number of characters.
    size_t m_len;

public:
    /// @brief Creates an empty view.
    string_view() : m_data(nullptr), m_len(0) {}
    /// @brief Views a null-terminated C string.
    /// @param data The string; nullptr gives an empty view.
    string_view(const char* data) : m_data(data) {
        m_len = (data) ? strlen(data) : 0;
    }
    /// @brief Views a given number of characters.
    /// @param data The first character.
    /// @param len The number of characters.
    string_view(const char* data, size_t len) : m_data(data), m_len(len) {}

    #ifdef HAS_STL_STRING
    /// @brief Views the characters of a std::string.
    ///
    /// Only where `<string>` is available (see the file description). The view
    /// becomes invalid when the std::string changes or is destroyed.
    /// @param std_str The string to view.
    string_view(const std::string& std_str) 
        : m_data(std_str.data()), m_len(std_str.length()) {}

    /// @brief Copies the characters into a new std::string.
    ///
    /// Only where `<string>` is available (see the file description).
    /// @return The copy.
    operator std::string() const {
        if (!m_data || m_len == 0) return std::string();
        return std::string(m_data, m_len);
    }
    #endif

    /// @brief Returns the number of characters.
    /// @return The length; a terminating null isn't counted unless the view
    ///         includes it.
    size_t size() const { return m_len; }
    /// @brief Returns the first character.
    /// @return A pointer to the characters, which aren't necessarily
    ///         null-terminated; nullptr for a default-constructed view.
    const char* data() const { return m_data; }

    /// @brief Returns the character at a position, without a bounds check.
    /// @param index The position, from 0; must be less than size().
    /// @return The character.
    char operator[](size_t index) const {
        return m_data[index]; 
    }
    
    /// @brief Returns the character at a position, with a bounds check.
    /// @param index The position, from 0.
    /// @return The character, or '\0' if index is out of range (an error is
    ///         logged).
    char at(size_t index) const {
        if (index >= m_len) {
            LOG(LogLevel::OP_ERROR, "string: index out of bounds");
            return '\0'; 
        }
        return m_data[index];
    }

    /// @brief Compares this view with another.
    /// @param other The view to compare with.
    /// @return A negative number, 0 or a positive number if this view sorts
    ///         before, equal to or after other.
    int compare(const string_view& other) const {
        size_t min_len = (m_len < other.m_len) ? m_len : other.m_len;
        
        const char* d1 = m_data ? m_data : "";
        const char* d2 = other.m_data ? other.m_data : "";
        
        int cmp = memcmp(d1, d2, min_len);
        if (cmp != 0) return cmp;
        
        if (m_len < other.m_len) return -1;
        if (m_len > other.m_len) return 1;
        return 0;
    }

    // 5. Safely handle C++20 spaceship vs C++11 standard operators
    #if __cplusplus >= 202002L
    /// @brief Compares this view with another, as compare() does (C++20 builds).
    /// @param other The view to compare with.
    /// @return The ordering of this view relative to other.
    std::strong_ordering operator<=>(const string_view& other) const {
        const char* d1 = m_data ? m_data : "";
        const char* d2 = other.m_data ? other.m_data : "";
        
        // Replaced std::min with ternary to avoid <algorithm> and macro clashes
        size_t len = (m_len < other.m_len) ? m_len : other.m_len; 
        int cmp = memcmp(d1, d2, len);
        
        if (cmp != 0) return cmp <=> 0;
        return m_len <=> other.m_len;
    }
    #else
    /// @brief Returns whether this view sorts before another (before C++20; see
    ///        compare()).
    /// @param other The view to compare with.
    /// @return true if this view sorts first.
    bool operator<(const string_view& other) const { return compare(other) < 0; }
    /// @brief Returns whether this view sorts after another (before C++20; see
    ///        compare()).
    /// @param other The view to compare with.
    /// @return true if this view sorts last.
    bool operator>(const string_view& other) const { return compare(other) > 0; }
    /// @brief Returns whether this view sorts before or equal to another (before
    ///        C++20; see compare()).
    /// @param other The view to compare with.
    /// @return true unless this view sorts after other.
    bool operator<=(const string_view& other) const { return compare(other) <= 0; }
    /// @brief Returns whether this view sorts after or equal to another (before
    ///        C++20; see compare()).
    /// @param other The view to compare with.
    /// @return true unless this view sorts before other.
    bool operator>=(const string_view& other) const { return compare(other) >= 0; }
    #endif

    /// @brief Returns whether two views hold the same characters.
    /// @param other The view to compare with.
    /// @return true if they are equal.
    bool operator==(const string_view& other) const { return compare(other) == 0; }
    /// @brief Returns whether two views hold different characters.
    /// @param other The view to compare with.
    /// @return true if they differ.
    bool operator!=(const string_view& other) const { return compare(other) != 0; }
    /// @brief Returns whether the view holds the same characters as a C string.
    /// @param str A null-terminated string; nullptr counts as empty.
    /// @return true if they are equal.
    bool operator==(const char* str) const { return compare(string_view(str)) == 0; }
    /// @brief Returns whether the view holds different characters from a C
    ///        string.
    /// @param str A null-terminated string; nullptr counts as empty.
    /// @return true if they differ.
    bool operator!=(const char* str) const { return compare(string_view(str)) != 0; }

    /// @brief Finds the first occurrence of a character.
    /// @param c The character to look for.
    /// @return Its position, or -1 if it isn't there.
    int indexOf(char c) const {
        for (size_t i = 0; i < m_len; ++i) {
            if (m_data[i] == c) return static_cast<int>(i);
        }
        return -1;
    }

    /// @brief Returns whether the view begins with the given characters.
    /// @param prefix The characters to look for.
    /// @return true if the view starts with prefix; always true for an empty
    ///         prefix.
    bool startsWith(const string_view& prefix) const {
        if (prefix.m_len > m_len) return false;
        if (prefix.m_len == 0) return true;
        
        const char* d1 = m_data ? m_data : "";
        const char* d2 = prefix.m_data ? prefix.m_data : "";
        
        return memcmp(d1, d2, prefix.m_len) == 0;
    }

    /// @brief Returns whether the view begins with a C string.
    /// @param prefix A null-terminated string; nullptr counts as empty.
    /// @return true if the view starts with prefix; always true for an empty
    ///         prefix.
    bool startsWith(const char* prefix) const {
        return startsWith(string_view(prefix));
    }

    /// @brief Finds the first occurrence of a substring.
    /// @param substr The characters to look for.
    /// @return The position where substr starts, 0 if substr is empty, or -1
    ///         if it isn't there.
    int find(const string_view& substr) const {
        if (substr.m_len == 0) return 0;
        if (substr.m_len > m_len) return -1;
        
        const char* d1 = m_data ? m_data : "";
        const char* d2 = substr.m_data ? substr.m_data : "";

        for (size_t i = 0; i <= m_len - substr.m_len; ++i) {
            if (memcmp(d1 + i, d2, substr.m_len) == 0) {
                return static_cast<int>(i);
            }
        }
        return -1;
    }

    /// @brief Finds the first occurrence of a C string.
    /// @param substr A null-terminated string; nullptr counts as empty.
    /// @return The position where substr starts, 0 if substr is empty, or -1
    ///         if it isn't there.
    int find(const char* substr) const {
        return find(string_view(substr));
    }

    /// @brief Writes the characters to the serial port (Arduino) or to
    ///        std::cout (other platforms).
    ///
    /// Writes nothing for a view with no data.
    void print() const {
        if (m_data) {
            #if defined(OPX_FRAMEWORK_ARDUINO)
            Serial.write((const uint8_t*)m_data, m_len);
            #else
            std::cout.write(m_data, m_len);
            #endif
        }
    }
};

/**
 * @brief Holds a modifiable, null-terminated string in a buffer of fixed
 *        capacity.
 *
 * The common base of FixedString and DynamicString. Take a `string &` (or a
 * `const string &`) to accept either. As a string_view of its own buffer, it
 * has all the read-only functions of string_view, and c_str() gives the text
 * null-terminated.
 *
 * Its capacity is set when it is created, and its own functions never grow
 * it: concat(), which appends, cuts text that doesn't fit (and logs a
 * warning), assignment cuts it without a warning, and replace() fails if the
 * result wouldn't fit. DynamicString overrides these to grow instead.
 *
 * Creating a string directly (from a C string, string_view, std::string,
 * Arduino `String`, or by copying) allocates its buffer on the heap, sized to
 * the text and at least 8 characters. On microcontrollers, where the heap
 * should not be used after setup, use FixedString.
 *
 * @keywords append, mutable text, std::string, Arduino String
 */
class string : public string_view {
    protected:
        /// The buffer: capacity_ characters plus a terminating null.
        char* buffer;
        /// How many characters the buffer holds, not counting the null.
        size_t capacity_; 
        /// Whether the destructor frees buffer.
        bool m_owns_memory;

        /// @brief Points the view at buffer again, after buffer is replaced.
        void sync_view() { m_data = buffer; }

        /// @brief Appends characters, cut to the space left (with a warning) if
        ///        they don't fit.
        /// @param str The characters to append.
        /// @param str_len The number of characters.
        /// @return buffer (never nullptr).
        char* append_impl(const char* str, size_t str_len) {
            size_t available_space = capacity_ - m_len;
            size_t to_copy = (str_len < available_space) ? str_len : available_space;
            
            if (str_len > available_space) {
                LOG(LogLevel::OP_WARNING, "string: truncating append");
            }
            
            memcpy(buffer + m_len, str, to_copy);
            m_len += to_copy;
            buffer[m_len] = '\0';
            
            sync_view();
            return buffer;
        }

        /// @brief Uses a buffer the subclass provides, without taking ownership,
        ///        and empties it.
        /// @param cap The capacity in characters.
        /// @param buf The buffer; it must hold cap + 1 bytes.
        string(size_t cap, char* buf)
            : string_view(buf, 0), buffer(buf), capacity_(cap), m_owns_memory(false) {
            buffer[0] = '\0';
        }

        /// @brief Returns the capacity to allocate for a request: at least 8.
        /// @param req The number of characters needed.
        /// @return The capacity to use.
        static size_t calc_min_cap(size_t req) { return (req < 8) ? 8 : req; }

    public:
        /// @brief Returns the text as a C string.
        /// @return The null-terminated text.
        const char *c_str() const { return buffer; };  
        /// @brief Returns the buffer for writing.
        ///
        /// It has room for capacity() characters plus a terminating null. Writing
        /// to it directly doesn't change size().
        /// @return The buffer.
        char* data() { return buffer; }
        /// @brief Returns how many characters the buffer holds.
        /// @return The capacity, not counting the terminating null.
        size_t capacity() const { return capacity_; };

        /// @brief Copies a C string into a new heap buffer sized to fit.
        /// @param cstr The null-terminated string to copy; nullptr gives an empty
        ///        string.
        string(const char *cstr) 
            : string_view(nullptr, 0), capacity_(0), m_owns_memory(true) 
        {
            size_t len = (cstr) ? strlen(cstr) : 0;
            capacity_ = calc_min_cap(len);
            
            buffer = new char[capacity_ + 1];
            if (len > 0) memcpy(buffer, cstr, len);
            m_len = len;
            buffer[m_len] = '\0';
            sync_view();
        }

        /// @brief Copies a given number of characters into a new heap buffer sized
        ///        to fit.
        /// @param data The characters to copy.
        /// @param size The number of characters.
        string(const char *data, size_t size) 
            : string_view(nullptr, 0), capacity_(calc_min_cap(size)), m_owns_memory(true) 
        {
            buffer = new char[capacity_ + 1];
            if (size > 0 && data) memcpy(buffer, data, size);
            m_len = size;
            buffer[m_len] = '\0';
            sync_view();
        }

        /// @brief Copies the characters of a view into a new heap buffer sized to
        ///        fit.
        /// @param sv The characters to copy.
        string(const string_view& sv) 
            : string_view(nullptr, 0), capacity_(calc_min_cap(sv.size())), m_owns_memory(true) 
        {
            buffer = new char[capacity_ + 1];
            if (sv.size() > 0) memcpy(buffer, sv.data(), sv.size());
            m_len = sv.size();
            buffer[m_len] = '\0';
            sync_view();
        }

        /// @brief Copies another string into a new heap buffer with at least the
        ///        same capacity.
        /// @param other The string to copy.
        string(const string& other) 
            : string_view(nullptr, 0), buffer(nullptr), capacity_(calc_min_cap(other.capacity_)), m_owns_memory(true)
        {
            buffer = new char[capacity_ + 1];    
            size_t to_copy = (other.m_len < capacity_) ? other.m_len : capacity_;
            if (to_copy > 0) memcpy(buffer, other.buffer, to_copy);
            m_len = to_copy;
            buffer[m_len] = '\0';
            sync_view();
        }

        /// @brief Takes over another string's buffer, leaving it empty with no
        ///        buffer.
        ///
        /// Don't move from a FixedString: its buffer is inside it, so the new string
        /// would point into it.
        /// @param other The string to move from.
        string(string&& other) noexcept
            : string_view(nullptr, 0), buffer(nullptr), capacity_(0), m_owns_memory(false)
        {
            *this = static_cast<string&&>(other);
        }

        /// @brief Frees this string's buffer and takes over another's, as the move
        ///        constructor does.
        /// @param other The string to move from.
        /// @return This string.
        string& operator=(string&& other) noexcept {
            if (this != &other) {
                if (m_owns_memory && buffer) delete[] buffer;
                
                buffer = other.buffer;
                capacity_ = other.capacity_;
                m_owns_memory = other.m_owns_memory;
                m_data = buffer;
                m_len = other.m_len;

                other.buffer = nullptr;
                other.m_data = nullptr;
                other.m_len = 0;
                other.capacity_ = 0;
                other.m_owns_memory = false;
            }
            return *this;
        }

        #ifdef HAS_STL_STRING
        /// @brief Copies a std::string into a new heap buffer sized to fit.
        ///
        /// Only where `<string>` is available (see the file description).
        /// @param std_str The string to copy.
        string(const std::string& std_str) 
        : string_view(nullptr, 0), capacity_(calc_min_cap(std_str.length())), m_owns_memory(true) 
        {
            buffer = new char[capacity_ + 1];
            if (!std_str.empty()) memcpy(buffer, std_str.data(), std_str.length());
            m_len = std_str.length();
            buffer[m_len] = '\0';
            sync_view();
        }
        /// @brief Copies the text into a new std::string.
        ///
        /// Only where `<string>` is available (see the file description).
        /// @return The copy.
        operator std::string() const {
            if (!buffer || m_len == 0) return std::string();
            return std::string(buffer, m_len);
        }
        #endif

        #if defined(OPX_FRAMEWORK_ARDUINO)
        /// @brief Copies an Arduino `String` into a new heap buffer sized to fit
        ///        (Arduino only).
        /// @param ard_str The string to copy.
        string(const String& ard_str)
            : string_view(nullptr, 0), capacity_(calc_min_cap(ard_str.length())), m_owns_memory(true)
        {
            buffer = new char[capacity_ + 1];
            if (ard_str.length() > 0) memcpy(buffer, ard_str.c_str(), ard_str.length());
            m_len = ard_str.length();
            buffer[m_len] = '\0';
            sync_view();
        }
        /// @brief Copies the text into a new Arduino `String` (Arduino only).
        /// @return The copy.
        operator String() const {
            return String(buffer);
        }
        #endif

        /// @brief Frees the buffer, if this string allocated it.
        virtual ~string() {
            if (m_owns_memory && buffer != nullptr) {
                delete[] buffer;
            }
        }

        /// @brief Returns a character for writing, without a bounds check.
        /// @param index The position, from 0; must be less than size().
        /// @return A reference to the character.
        char& operator[](size_t index) { return buffer[index]; }

        /// @brief Returns a character for writing, with a bounds check.
        /// @param index The position, from 0.
        /// @return A reference to the character. If index is out of range, an error
        ///         is logged and the reference is to the last character instead (or
        ///         to the terminating null of an empty string).
        char& at(size_t index) {
            if (index >= m_len) {
                LOG(LogLevel::OP_ERROR, "string: index out of bounds");
                return buffer[m_len > 0 ? m_len - 1 : 0]; 
            }
            return buffer[index];
        }

        /// @brief Replaces the text with a C string, cut without a warning to
        ///        capacity().
        /// @param str The null-terminated string to copy; nullptr empties the
        ///        string.
        /// @return This string.
        string& operator=(const char* str) {
            if (str == nullptr) {
                m_len = 0; buffer[0] = '\0'; sync_view(); return *this;
            }
            
            size_t str_len = strlen(str);
            size_t to_copy = (str_len < capacity_) ? str_len : capacity_;
            
            if (buffer) {
                memcpy(buffer, str, to_copy);
                m_len = to_copy;
                buffer[m_len] = '\0';
                sync_view();
            } else {
                LOG(LogLevel::OP_ERROR, "string: buffer is NULL in operator=");
            }
            return *this;
        }

        /// @brief Replaces the text with another string's, cut without a warning to
        ///        capacity().
        /// @param other The string to copy.
        /// @return This string.
        string& operator=(const string& other) {
            if (this != &other) {
                size_t to_copy = (other.m_len < capacity_) ? other.m_len : capacity_;
                memcpy(buffer, other.buffer, to_copy);
                m_len = to_copy;
                buffer[m_len] = '\0';
                sync_view();
            }
            return *this;
        }

        /// @brief Appends a character, unless the string is full (a warning is
        ///        logged).
        /// @param c The character.
        /// @return true.
        virtual bool concat(const char c) { return append_impl(&c, 1) != nullptr; }
        /// @brief Appends a C string, cut to the space left (with a warning) if it
        ///        doesn't fit.
        /// @param str The null-terminated string.
        /// @return true, even if it was cut; false if str is nullptr.
        virtual bool concat(const char* str) { 
            if (!str) return false;
            return append_impl(str, strlen(str)) != nullptr; 
        }
        /// @brief Appends the characters of a view, cut to the space left (with a
        ///        warning) if they don't fit.
        /// @param sv The characters to append.
        /// @return true, even if they were cut.
        virtual bool concat(const string_view& sv) { 
            return append_impl(sv.data(), sv.size()) != nullptr; 
        }
        /// @brief Appends a number in decimal, cut to the space left (with a
        ///        warning) if it doesn't fit.
        /// @param num The number.
        /// @return true, even if it was cut; false if formatting failed.
        virtual bool concat(int num) {
            char num_str[12];
            int len = snprintf(num_str, sizeof(num_str), "%d", num);
            if (len < 0) return false;
            return concat(string_view(num_str, len)); 
        }
        /// @brief Appends a number with two decimal places, cut to the space left
        ///        (with a warning) if it doesn't fit.
        /// @param num The number.
        /// @return true, even if it was cut; false if formatting failed.
        virtual bool concat(float num) {
            char num_str[32];
            int len = snprintf(num_str, sizeof(num_str), "%.2f", num); 
            if (len < 0) return false;
            return concat(string_view(num_str, len));
        }

        /// @brief Appends another string; same as concat().
        /// @param other The string to append.
        /// @return The result of concat().
        bool operator+=(const string& other) { return concat(other); }
        
        /// @brief Replaces the first occurrence of one C string with another.
        /// @param old_str The text to find.
        /// @param new_str The text to put in its place.
        /// @return true if it was replaced; false if either argument is nullptr,
        ///         old_str isn't found, or the result wouldn't fit in capacity()
        ///         (the string is then unchanged).
        virtual bool replace(const char* old_str, const char* new_str) {
            if (!old_str || !new_str) return false;
            int index = find(old_str);
            if (index == -1) return false;

            size_t old_len = strlen(old_str);
            size_t new_len = strlen(new_str);
            size_t new_total_len = m_len - old_len + new_len;
            
            if (new_total_len > capacity_) return false; 

            char* match_start = buffer + index;
            char* tail_start = match_start + old_len;
            size_t tail_len = m_len - (index + old_len);
            
            memmove(match_start + new_len, tail_start, tail_len);
            memcpy(match_start, new_str, new_len);
            
            m_len = new_total_len;
            buffer[m_len] = '\0';
            sync_view();      
            return true;
        }
};

/// @brief Converts a number to a new string, in decimal.
///
/// The string's buffer is allocated on the heap.
/// @param num The number.
/// @return The new string.
inline string to_string(int num) {
    char num_str[12];
    snprintf(num_str, sizeof(num_str), "%d", num);
    return string(num_str);
}
/// @brief Converts a number to a new string, with two decimal places.
///
/// The string's buffer is allocated on the heap.
/// @param num The number.
/// @return The new string.
inline string to_string(float num) {
    char num_str[32];
    snprintf(num_str, sizeof(num_str), "%.2f", num); 
    return string(num_str); 
}
/// @brief Copies a C string into a new string.
///
/// The string's buffer is allocated on the heap.
/// @param str The null-terminated string; nullptr gives an empty string.
/// @return The new string.
inline string to_string(const char* str) { return string(str); }
/// @brief Makes a new one-character string.
///
/// The string's buffer is allocated on the heap.
/// @param c The character.
/// @return The new string.
inline string to_string(const char c) { char str[2] = {c, '\0'}; return string(str); }

/**
 * @brief Holds up to N characters in a buffer inside the object, never using
 *        the heap.
 *
 * Use it on microcontrollers, and anywhere the heap mustn't be used, such as
 * the main loop: its N + 1 bytes (room for a terminating null) are part of
 * the object, wherever the object lives. It never grows. Text that doesn't
 * fit is cut to N characters: concat() and the (buffer, length) constructor
 * log a warning, while assignment and the C-string constructor cut without
 * one. For text whose length isn't known in advance on a PC, use
 * DynamicString.
 *
 * It can be passed wherever a `string &` is expected. Don't move from it
 * into a plain string (see string's move constructor).
 *
 * @tparam N The most characters it holds, not counting the terminating null.
 *
 * @keywords no heap, static buffer, microcontroller, truncation
 */
template <size_t N>
class FixedString : public string {
    public:
        /// @brief Creates an empty string.
        FixedString() : string(N, storage) {}
        /// @brief Copies another FixedString of the same size.
        /// @param other The string to copy.
        FixedString(const FixedString &other) : string(N, storage) { 
            string::operator=(other); 
        }

        /// @brief Replaces the text with another FixedString's.
        /// @param other The string to copy.
        /// @return This string.
        FixedString& operator=(const FixedString &other) {
            if (this != &other) {
                string::operator=(other); 
            }
            return *this;
        }

        /// @brief Copies a C string, cut without a warning to N characters.
        /// @param str The null-terminated string; nullptr gives an empty string.
        FixedString(const char* str) : string(N, storage) {
            string::operator=(str); 
        }

        /// @brief Copies a given number of characters, cut to N (with a warning)
        ///        if there are more.
        /// @param buffer The characters to copy.
        /// @param len The number of characters.
        FixedString(const char* buffer, size_t len) : string(N, storage) {
            size_t to_copy = (len < N) ? len : N;
            if (len > N) {
                LOG(LogLevel::OP_WARNING, "string: truncating initialization");
            }
            if (buffer && to_copy > 0) {
                memcpy(storage, buffer, to_copy);
            }
            storage[to_copy] = '\0';
            m_len = to_copy;
            sync_view();
        }
        
    private:
        char storage[N+1];
};

/**
 * @brief Holds a string in a heap buffer that grows as text is added.
 *
 * Use it on a PC, or on a microcontroller only during setup: each time it
 * grows it allocates a new buffer on the heap and frees the old one, which
 * can fragment a small heap. Where the heap mustn't be used, use FixedString.
 *
 * It grows when you append (concat(), including numbers), replace(), or
 * assign another DynamicString. Assigning a C string or a plain string
 * doesn't grow it: the text is cut to capacity(), as in string. Call
 * resize() first if you need the room.
 *
 * @keywords heap allocation, growable, resizable, PC
 */
class DynamicString : public string {
    public:
        /// @brief Creates an empty string with room for a given number of
        ///        characters.
        /// @param initial_capacity The initial capacity; at least 8 is used.
        explicit DynamicString(size_t initial_capacity) 
            : string(calc_min_cap(initial_capacity), new char[calc_min_cap(initial_capacity) + 1]) {
            m_owns_memory = true;
            buffer[0] = '\0';
            sync_view();
        }

        /// @brief Copies a C string into a buffer sized to fit.
        /// @param cstr The null-terminated string; nullptr gives an empty string.
        DynamicString(const char* cstr) : string(cstr) {}

        /// @brief Copies another DynamicString into a new buffer with at least the
        ///        same capacity.
        /// @param other The string to copy.
        DynamicString(const DynamicString& other) 
            : string(calc_min_cap(other.capacity()), new char[calc_min_cap(other.capacity()) + 1]) { 
             m_owns_memory = true;
             string::operator=(other); 
        }
        /// @brief Takes over another DynamicString's buffer, leaving it empty.
        /// @param other The string to move from.
        DynamicString(DynamicString&& other) noexcept : string(static_cast<DynamicString&&>(other)) {}

        using string::operator=; 

        /// @brief Replaces the text with another DynamicString's, growing the buffer
        ///        if needed.
        /// @param other The string to copy.
        /// @return This string.
        DynamicString& operator=(const DynamicString& other) {
            if (this != &other) {
                if (other.size() > capacity_) resize(other.size());
                string::operator=(other);
            }
            return *this;
        }

        /// @brief Frees this string's buffer and takes over another's.
        /// @param other The string to move from.
        /// @return This string.
        DynamicString& operator=(DynamicString&& other) noexcept {
            string::operator=(static_cast<DynamicString&&>(other)); // Fixed for Arduino
            return *this;
        }

        /// @brief Grows the buffer to hold at least a given number of characters,
        ///        keeping the text.
        ///
        /// Does nothing if the capacity is already enough; it never shrinks. The
        /// new capacity is double the old one while that is under 64 characters,
        /// then 16 more each time; if that still isn't enough, min_capacity + 16.
        /// @param min_capacity The number of characters needed.
        void resize(size_t min_capacity) {
            if (min_capacity <= capacity_) return;
            size_t new_cap;
            
            if (capacity_ == 0) new_cap = min_capacity;
            else if (capacity_ < 64) new_cap = capacity_ * 2;
            else new_cap = capacity_ + 16; 
            
            if (new_cap < min_capacity) new_cap = min_capacity + 16; 
            if (new_cap < 8) new_cap = 8;

            char* new_buf = new char[new_cap + 1];
            if (!new_buf) return;

            if (m_len > 0) memcpy(new_buf, buffer, m_len);
            new_buf[m_len] = '\0';

            delete[] buffer;
            buffer = new_buf;
            capacity_ = new_cap;
            sync_view();
        }

        /// @brief Appends a C string, growing the buffer if needed.
        /// @param str The null-terminated string.
        /// @return true; false if str is nullptr.
        bool concat(const char* str) override {
            if (str == nullptr) return false;
            size_t str_len = strlen(str);
            if (m_len + str_len > capacity_) resize(m_len + str_len);
            return string::concat(str);
        }

        /// @brief Appends a character, growing the buffer if needed.
        /// @param c The character.
        /// @return true.
        bool concat(char c) override {
            if (m_len + 1 > capacity_) resize(m_len + 1);
            return string::concat(c);
        }
        
        /// @brief Appends the characters of a view, growing the buffer if needed.
        /// @param sv The characters to append.
        /// @return true.
        bool concat(const string_view& sv) override {
            if (m_len + sv.size() > capacity_) resize(m_len + sv.size());
            return string::concat(sv);
        }

        /// @brief Replaces the first occurrence of one C string with another,
        ///        growing the buffer if needed.
        ///
        /// Unlike string::replace(), neither argument may be nullptr.
        /// @param old_str The text to find.
        /// @param new_str The text to put in its place.
        /// @return true if it was replaced; false if old_str isn't found.
        bool replace(const char* old_str, const char* new_str) override {
            int index = find(old_str);
            if (index == -1) return false;

            size_t old_len = strlen(old_str);
            size_t new_len = strlen(new_str);
            
            size_t projected_len;
            if (new_len >= old_len) projected_len = m_len + (new_len - old_len);
            else projected_len = m_len - (old_len - new_len);

            if (projected_len > capacity_) resize(projected_len);
            return string::replace(old_str, new_str);
        }
};