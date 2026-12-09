//
// Created by dunamis on 26/01/2026.
//

/**
 * @file
 * @brief Defines ValueSource, which carries one command parameter, telemetry
 *        value or setting of any supported type, and the ValueType codes it
 *        uses.
 */

#pragma once

#include "opx/shared/core/Config.h"   // IWYU pragma: keep
#include "opx/shared/core/platform.h" // IWYU pragma: keep

#ifndef OPX_TARGET_AVR
#include <type_traits>
#endif
#include "opx/shared/utils/Logger.h"
#include "string.hpp"

/**
 * @brief Identifies the type of value a ValueSource holds.
 *
 * Stored in the high 4 bits of the value's typeAndSize byte, and sent with
 * the value on the wire.
 */
enum class ValueType : uint8_t {
  EMPTY = 0x0,  ///< No value.
  UINT8 = 0X1,  ///< `uint8_t`, 1 byte.
  INT8 = 0x2,   ///< `int8_t`, 1 byte.
  FLOAT = 0x3,  ///< `float`, 4 bytes.
  UINT16 = 0x4, ///< `uint16_t`, 2 bytes.
  INT16 = 0x5,  ///< `int16_t`, 2 bytes.
  UINT32 = 0x6, ///< `uint32_t`, 4 bytes.
  INT32 = 0x7,  ///< `int32_t`, 4 bytes.
  STRING = 0x8  ///< Text of up to 15 characters, stored null-terminated.
};

/**
 * @brief Returns a short name for a value type, for log messages.
 *
 * Only INT32, UINT16, FLOAT and STRING have names ("int32", "uint16",
 * "float", "string"); every other type, including UINT8, returns "empty".
 *
 * @param t The type to name.
 * @return The name, as a string literal.
 */
inline const char *typeToString(const ValueType t) {
  switch (t) {
  case ValueType::INT32:
    return "int32";
  case ValueType::UINT16:
    return "uint16";
  case ValueType::FLOAT:
    return "float";
  case ValueType::STRING:
    return "string";
  default:
    return "empty";
  }
}

/**
 * @brief Gives the ValueType code and size in bytes of a numeric C++ type.
 *
 * Defined for the seven numeric types a ValueSource can hold (`uint8_t`,
 * `int8_t`, `uint16_t`, `int16_t`, `uint32_t`, `int32_t`, `float`), each with
 * a `type` and a `size` member. Using it with any other type doesn't compile,
 * which is how ValueSource::pack() and ValueSource::unpack() reject
 * unsupported types.
 *
 * @tparam T_ The C++ type.
 *
 * @keywords type mapping, compile-time, sizeof, template specialization
 */
template <class T_> struct TypeTraits;

/// @cond
template <> struct TypeTraits<uint8_t> {
  static constexpr ValueType type = ValueType::UINT8;
  static constexpr int size = 1;
};

template <> struct TypeTraits<int8_t> {
  static constexpr ValueType type = ValueType::INT8;
  static constexpr int size = 1;
};

template <> struct TypeTraits<float> {
  static constexpr ValueType type = ValueType::FLOAT;
  static constexpr int size = 4;
};

template <> struct TypeTraits<uint16_t> {
  static constexpr ValueType type = ValueType::UINT16;
  static constexpr int size = 2;
};

template <> struct TypeTraits<int16_t> {
  static constexpr ValueType type = ValueType::INT16;
  static constexpr int size = 2;
};

template <> struct TypeTraits<uint32_t> {
  static constexpr ValueType type = ValueType::UINT32;
  static constexpr int size = 4;
};

template <> struct TypeTraits<int32_t> {
  static constexpr ValueType type = ValueType::INT32;
  static constexpr int size = 4;
};
/// @endcond

#pragma pack(push, 1)
/**
 * @brief Stores one value of any supported type, and remembers which type it
 *        is.
 *
 * Every command parameter (Command::params), telemetry value (Telemetry) and
 * setting (SettingsData) is a ValueSource. It needs no heap memory: it is 17
 * bytes, packed so the layout is the same on every platform.
 *
 * **Supported types.** `uint8_t`, `int8_t`, `uint16_t`, `int16_t`,
 * `uint32_t`, `int32_t`, `float`, and strings of up to 15 characters. Assign
 * or construct from any of them and the value records its type (getType()).
 * A string is copied into the object; a longer one is cut to its first 15
 * characters, with a warning in the log. A default-constructed or cleared
 * ValueSource is empty (ValueType::EMPTY), and so is one set from a null
 * `const char *`.
 *
 * **Reading a value safely.** Convert it to the exact type it holds, for
 * example `static_cast<uint8_t>(v)` or `v.unpack<uint8_t>()`. There is no
 * conversion between types: if the type you ask for isn't the stored one,
 * you get 0, with no error and nothing in the log. This includes types that
 * would hold the value, such as reading a `uint8_t` value as `uint16_t`. Be
 * careful with implicit conversions to types that aren't in the list above:
 * `double d = v;` gives 0 unless the value is a `float`, and what `int x = v;`
 * does depends on the platform: it gives 0 unless the value is an `int32_t`
 * on a PC or an `int16_t` on AVR, and where `int32_t` is `long` it doesn't
 * compile. Read into the exact type instead. When the type isn't known in
 * advance, check getType() first.
 *
 * Strings are read with `static_cast<const char *>(v)`, which gives a
 * null-terminated C string, or unpackString(), which gives a string_view of
 * the characters; its size() is the string's length, not counting the null.
 * Both point into the ValueSource, so they are only valid while it exists
 * and isn't changed. If the value isn't a string, both give an empty string.
 *
 * **The typeAndSize byte.** The first byte of a ValueSource, which is sent
 * before the value's bytes on the wire so the receiver knows how many follow
 * (getDataSize()):
 * - High 4 bits: the ValueType code.
 * - Low 4 bits: a size field. For a string, its length in characters (0 to
 *   15); the data holds that many characters plus a terminating null. For a
 *   numeric type, the number of values minus one; OmniPlexus always stores a
 *   single value, so this is 0.
 *
 * Most code never touches this byte. The low-level functions that do
 * (setTypeAndSizeRaw(), getDataMutable() and the others) are for encoders.
 *
 * @keywords variant, tagged union, type mismatch, conversion, string
 *           parameter
 */
class ValueSource {
protected:
  /// Type code (high 4 bits) and size field (low 4 bits).
  uint8_t typeAndSize = 0x00;
  /// The value's bytes; a string is stored with a terminating null.
  uint8_t data[16]{};

public:
  /// @brief Creates an empty value (ValueType::EMPTY).
  ValueSource() = default;

  /// @brief Stores a `uint8_t`.
  /// @param value The value to store.
  ValueSource(uint8_t value) { pack(value); }

  /// @brief Stores an `int8_t`.
  /// @param value The value to store.
  ValueSource(int8_t value) { pack(value); }

  /// @brief Stores a `uint16_t`.
  /// @param value The value to store.
  ValueSource(uint16_t value) { pack(value); }

  /// @brief Stores an `int16_t`.
  /// @param value The value to store.
  ValueSource(int16_t value) { pack(value); }

  /// @brief Stores a `uint32_t`.
  /// @param value The value to store.
  ValueSource(uint32_t value) { pack(value); }

  /// @brief Stores an `int32_t`.
  /// @param value The value to store.
  ValueSource(int32_t value) { pack(value); }

  /// @brief Stores a `float`.
  /// @param value The value to store.
  ValueSource(float value) { pack(value); }

  /// @brief Stores a copy of a string, cut to 15 characters if longer.
  /// @param value The string to copy.
  ValueSource(const string_view &value) {
    packString(value.data(), value.size());
  }

  /// @brief Stores a copy of a C string, cut to 15 characters if longer.
  /// @param value The null-terminated string to copy; nullptr gives an empty
  ///        value.
  ValueSource(const char *value) {
    packString(value, value ? strlen(value) : 0);
  }

  /// @brief Replaces the value with a `uint8_t`.
  /// @param value The value to store.
  /// @return This object.
  ValueSource &operator=(uint8_t value) {
    pack(value);
    return *this;
  }

  /// @brief Replaces the value with an `int8_t`.
  /// @param value The value to store.
  /// @return This object.
  ValueSource &operator=(int8_t value) {
    pack(value);
    return *this;
  }

  /// @brief Replaces the value with a `uint16_t`.
  /// @param value The value to store.
  /// @return This object.
  ValueSource &operator=(uint16_t value) {
    pack(value);
    return *this;
  }

  /// @brief Replaces the value with an `int16_t`.
  /// @param value The value to store.
  /// @return This object.
  ValueSource &operator=(int16_t value) {
    pack(value);
    return *this;
  }

  /// @brief Replaces the value with a `uint32_t`.
  /// @param value The value to store.
  /// @return This object.
  ValueSource &operator=(uint32_t value) {
    pack(value);
    return *this;
  }

  /// @brief Replaces the value with an `int32_t`.
  /// @param value The value to store.
  /// @return This object.
  ValueSource &operator=(int32_t value) {
    pack(value);
    return *this;
  }

  /// @brief Replaces the value with a `float`.
  /// @param value The value to store.
  /// @return This object.
  ValueSource &operator=(float value) {
    pack(value);
    return *this;
  }

  /// @brief Replaces the value with a copy of a C string, cut to 15
  ///        characters if longer.
  /// @param value The null-terminated string to copy; nullptr empties the
  ///        value.
  /// @return This object.
  ValueSource &operator=(const char *value) {
    packString(value, value ? strlen(value) : 0);
    return *this;
  }

  /// @brief Replaces the value with a copy of a string, cut to 15 characters
  ///        if longer.
  /// @param value The string to copy.
  /// @return This object.
  ValueSource &operator=(const string_view &value) {
    packString(value.data(), value.size());
    return *this;
  }

  /// @brief Reads the value as a `uint8_t`.
  /// @return The value, or 0 if it isn't a `uint8_t`.
  operator uint8_t() const { return unpack<uint8_t>(); }

  /// @brief Reads the value as an `int8_t`.
  /// @return The value, or 0 if it isn't an `int8_t`.
  operator int8_t() const { return unpack<int8_t>(); }

  /// @brief Reads the value as a `uint16_t`.
  /// @return The value, or 0 if it isn't a `uint16_t`.
  operator uint16_t() const { return unpack<uint16_t>(); }

  /// @brief Reads the value as an `int16_t`.
  /// @return The value, or 0 if it isn't an `int16_t`.
  operator int16_t() const { return unpack<int16_t>(); }

  /// @brief Reads the value as a `uint32_t`.
  /// @return The value, or 0 if it isn't a `uint32_t`.
  operator uint32_t() const { return unpack<uint32_t>(); }

  /// @brief Reads the value as an `int32_t`.
  /// @return The value, or 0 if it isn't an `int32_t`.
  operator int32_t() const { return unpack<int32_t>(); }

  /// @brief Reads the value as a `float`.
  /// @return The value, or 0 if it isn't a `float`.
  operator float() const { return unpack<float>(); }

  /// @brief Reads the value as a C string.
  ///
  /// The pointer is into this object, so it is only valid while the object
  /// exists and isn't changed.
  /// @return The stored string, null-terminated; "" if the value isn't a
  ///         string.
  operator const char *() const {
    return getType() == ValueType::STRING ? reinterpret_cast<const char *>(data)
                                          : "";
  }

  /// @brief Reads the value as a string_view; same as unpackString().
  /// @return A view of the stored characters, without the terminating null;
  ///         an empty view if the value isn't a string.
  operator string_view() const { return unpackString(); }

  /// @brief Sets the typeAndSize byte from a type and a size field.
  ///
  /// Low-level: the stored bytes don't change. To store a value, assign it
  /// instead.
  /// @param type The value type (high 4 bits).
  /// @param sizeValue The size field (low 4 bits; higher bits are ignored):
  ///        a string's length, or 0 for a numeric value.
  void setTypeAndSize(ValueType type, uint8_t sizeValue) {
    typeAndSize = (static_cast<uint8_t>(type) << 4) | (sizeValue & 0x0F);
  }

  /// @brief Returns how many data bytes the value uses, according to its
  ///        typeAndSize byte.
  /// @return 0 for an empty value or an unknown type code; for a string, its
  ///         length plus 1 for the terminating null; for a numeric type, the
  ///         type's size times (size field + 1).
  size_t getDataSize() const {
    const uint8_t type = (typeAndSize >> 4) & 0x0F;
    const uint8_t size = typeAndSize & 0x0F;

    switch (type) {
    case static_cast<uint8_t>(ValueType::EMPTY):
      return 0;
    case static_cast<uint8_t>(ValueType::INT8):
    case static_cast<uint8_t>(ValueType::UINT8):
      return 1 * (size + 1);
    case static_cast<uint8_t>(ValueType::INT16):
    case static_cast<uint8_t>(ValueType::UINT16):
      return 2 * (size + 1);
    case static_cast<uint8_t>(ValueType::INT32):
    case static_cast<uint8_t>(ValueType::UINT32):
    case static_cast<uint8_t>(ValueType::FLOAT):
      return 4 * (size + 1);
    case static_cast<uint8_t>(ValueType::STRING):
      return size + 1; // Adding 1 for null terminator when reading
    default:
      return 0;
    }
  }

  /// @brief Returns the typeAndSize byte.
  /// @return The type code in the high 4 bits and the size field in the low
  ///         4 bits.
  uint8_t getTypeAndSize() const { return typeAndSize; }

  /// @brief Returns the stored bytes, for encoders.
  /// @return The 16-byte data buffer; its first getDataSize() bytes are in
  ///         use.
  const uint8_t *getData() const { return data; }

  /// @brief Sets the typeAndSize byte as received, for decoders.
  ///
  /// The byte isn't checked and the stored bytes don't change; fill them
  /// through getDataMutable().
  /// @param value The typeAndSize byte.
  void setTypeAndSizeRaw(const uint8_t value) { typeAndSize = value; }

  /// @brief Returns the data buffer for writing, for decoders.
  /// @return The 16-byte data buffer. Writing past 16 bytes overflows it.
  uint8_t *getDataMutable() { return data; }

  /**
   * @brief Checks that a received value is well formed before a decoder
   *        stores it.
   *
   * Call it on every value read from the wire, before copying its bytes in
   * with setTypeAndSizeRaw() and getDataMutable(), and reject the frame if it
   * returns false. A malformed typeAndSize byte can make getDataSize() larger
   * than the 16-byte data buffer, and a string without its terminating null
   * would be read past the end of the buffer.
   *
   * Accepts exactly what OmniPlexus senders produce:
   * - ValueType::EMPTY or one of the seven numeric types, with a size field
   *   of 0 (a single value; arrays aren't supported).
   * - ValueType::STRING whose last data byte, at the index given by the size
   *   field, is a null.
   *
   * Type codes 9 to 15 are rejected. Nothing is repaired: a string without
   * its null is rejected, not terminated.
   *
   * @param typeAndSize The typeAndSize byte as received.
   * @param bytes The value's data bytes as received. As many bytes as
   *        `typeAndSize` says (getDataSize()) must be readable; only a
   *        string's last byte is read.
   * @return true if the value is well formed; false otherwise.
   *
   * @keywords validation, malformed, untrusted input, buffer overflow
   */
  static bool isValidWireValue(const uint8_t typeAndSize,
                               const uint8_t *bytes) {
    const uint8_t type = (typeAndSize >> 4) & 0x0F;
    const uint8_t size = typeAndSize & 0x0F;

    if (type == static_cast<uint8_t>(ValueType::STRING)) {
      return bytes != nullptr && bytes[size] == '\0';
    }
    if (type > static_cast<uint8_t>(ValueType::INT32)) {
      return false; // codes 9-15
    }
    // EMPTY and the numeric types: a single value only.
    return size == 0;
  }

  /// @brief Stores a numeric value; same as assigning it.
  /// @tparam T One of the seven supported numeric types; others don't
  ///         compile.
  /// @param value The value to store.
  // Numerical pack
  template <typename T> void pack(T value) {
#ifndef OPX_TARGET_AVR
    static_assert(std::is_arithmetic<T>::value,
                  "Value must be arithmetic. Use packString() for strings");
    static_assert(std::is_trivially_copyable<T>::value,
                  "T must be trivially copyable");
    static_assert(sizeof(T) <= 16, "Value too big for 16-byte buffer");
#endif
    setTypeAndSize(TypeTraits<T>::type, 0);
    memcpy(data, &value, TypeTraits<T>::size);
  }

  /// @brief Stores a copy of a string of a given length.
  ///
  /// A string longer than 15 characters is cut to its first 15, with a
  /// warning in the log.
  /// @param src The characters to copy; they don't need a terminating null.
  ///        nullptr empties the value.
  /// @param len The number of characters.
  // String pack
  void packString(const char *src, size_t len) {
    if (!src) {
      clear();
      return;
    }

    if (len >= 16) {
      LOG(LogLevel::OP_WARNING, "String truncated to 15 chars + null");
      len = 15;
    }

    setTypeAndSize(ValueType::STRING, static_cast<uint8_t>(len));
    memcpy(data, src, len);
    data[len] = '\0';
  }

  /// @brief Reads the value as type T.
  /// @tparam T One of the seven supported numeric types; others don't
  ///         compile.
  /// @return The value if it is exactly a T; otherwise T{} (0), without a log
  ///         message.
  template <typename T> T unpack() const {
#ifndef OPX_TARGET_AVR
    static_assert(std::is_arithmetic<T>::value,
                  "Use unpackString() for strings");
#endif
    T result;
    if (getType() != TypeTraits<T>::type) {
      return T{};
    }
    memcpy(&result, data, TypeTraits<T>::size);
    return result;
  }

  /// @brief Reads the value as a string.
  ///
  /// The view points into this object, so it is only valid while the object
  /// exists and isn't changed.
  /// @return A view of the stored characters. Its size() is the string's
  ///         length, not counting the terminating null. An empty view if the
  ///         value isn't a string (ValueType::STRING).
  string_view unpackString() const {
    if (getType() != ValueType::STRING) {
      return string_view("", 0);
    }
    // The size field is the length; the '\0' after it isn't part of the view.
    return string_view(reinterpret_cast<const char *>(data),
                       typeAndSize & 0x0F);
  }

  /// @brief Empties the value (ValueType::EMPTY) and zeroes its bytes.
  void clear() {
    typeAndSize = 0x00;
    memset(data, 0, sizeof(data));
  }

  /// @brief Sets the value to the zero value of a type: 0, 0.0 or an empty
  ///        string.
  /// @param type The type; ValueType::EMPTY or an unknown code empties the
  ///        value.
  void initDefault(ValueType type) {
    memset(data, 0, sizeof(data));
    switch (type) {
    case ValueType::UINT8:
      setTypeAndSize(ValueType::UINT8, 0);
      break;
    case ValueType::INT8:
      setTypeAndSize(ValueType::INT8, 0);
      break;
    case ValueType::UINT16:
      setTypeAndSize(ValueType::UINT16, 0);
      break;
    case ValueType::INT16:
      setTypeAndSize(ValueType::INT16, 0);
      break;
    case ValueType::UINT32:
      setTypeAndSize(ValueType::UINT32, 0);
      break;
    case ValueType::INT32:
      setTypeAndSize(ValueType::INT32, 0);
      break;
    case ValueType::FLOAT:
      setTypeAndSize(ValueType::FLOAT, 0);
      break;
    case ValueType::STRING:
      setTypeAndSize(ValueType::STRING, 0);
      break;
    default:
      clear();
      break;
    }
  }

  /// @brief Returns whether the value is empty.
  /// @return true if it holds no value (ValueType::EMPTY).
  bool isEmpty() const { return getType() == ValueType::EMPTY; }

  /// @brief Returns the type of the stored value.
  /// @return The type code from the typeAndSize byte.
  ValueType getType() const {
    return static_cast<ValueType>((typeAndSize >> 4) & 0x0F);
  }
};
#pragma pack(pop)

static_assert(sizeof(ValueSource) == 17,
              "ValueSource must be exactly 17 bytes");
