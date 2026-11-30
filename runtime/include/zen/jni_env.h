#pragma once

#include <cstdarg>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace zen {

// Minimal, ABI-compatible 32-bit JNI types (no JVM dependency required).
using jboolean = uint8_t;
using jbyte = int8_t;
using jchar = uint16_t;
using jshort = int16_t;
using jint = int32_t;
using jlong = int64_t;
using jfloat = float;
using jdouble = double;
using jsize = jint;

struct _jobject;
using jobject = _jobject*;
using jclass = jobject;
using jstring = jobject;
using jarray = jobject;
using jbyteArray = jobject;
using jthrowable = jobject;

struct _jmethodID;
using jmethodID = _jmethodID*;
struct _jfieldID;
using jfieldID = _jfieldID*;

union jvalue {
    jboolean z;
    jbyte b;
    jchar c;
    jshort s;
    jint i;
    jlong j;
    jfloat f;
    jdouble d;
    jobject l;
};

struct FakeJNIEnv;
using JNIEnv = const struct JNINativeInterface_*;
using JavaVM = const struct JNIInvokeInterface_*;

// Callback signature for registered Java methods.
// `args` contains the unpacked arguments matching the method's JNI signature.
using JniMethodHandler = std::function<jvalue(FakeJNIEnv& env, const std::vector<jvalue>& args)>;

// Reusable Fake JNI runtime: manages fake jobjects/jstrings/jbyteArrays and dispatches
// CallStatic*Method / Call*Method to C++ game-plugin handlers.
class FakeJNIEnv {
public:
    FakeJNIEnv();
    ~FakeJNIEnv();

    JNIEnv* env_ptr() { return &env_ptr_; }
    JavaVM* vm_ptr() { return &vm_ptr_; }

    // Register a handler for class+method+signature (e.g. "com/gamevil/nexus2/Natives", "readAssete", "(Ljava/lang/String;)[B")
    void register_method(const std::string& class_name,
                         const std::string& method_name,
                         const std::string& signature,
                         JniMethodHandler handler);

    // Object helpers for plugin callbacks
    jstring new_string_utf(const std::string& s);
    std::string get_string_utf(jstring s) const;

    jbyteArray new_byte_array(const uint8_t* data, size_t len);
    jbyteArray new_byte_array(const std::vector<uint8_t>& data);
    std::vector<uint8_t> get_byte_array(jbyteArray arr) const;

    jarray new_int_array(const int32_t* data, size_t len);
    jint* get_int_array_elements(jarray arr);
    jarray new_float_array(const float* data, size_t len);
    jfloat* get_float_array_elements(jarray arr);

    jclass find_class(const char* name);
    jmethodID get_method_id(jclass cls, const char* name, const char* sig);

    // Internal dispatch used by the JNIEnv vtable
    jvalue invoke_method_v(jmethodID mid, va_list ap);
    jvalue invoke_method_a(jmethodID mid, const jvalue* args);

    // Raw memory access for GetByteArrayElements / GetStringUTFChars
    const char* get_string_chars(jstring s);
    jsize get_string_length(jstring s) const;
    jsize get_array_length(jarray arr) const;
    jbyte* get_byte_array_elements(jbyteArray arr);
    void get_byte_array_region(jbyteArray arr, jsize start, jsize len, jbyte* buf) const;
    void set_byte_array_region(jbyteArray arr, jsize start, jsize len, const jbyte* buf);

    jobject new_global_ref(jobject obj);
    void delete_local_ref(jobject obj);
    void delete_global_ref(jobject obj);

private:
    struct ObjectRecord {
        enum class Kind { Class, String, ByteArray, IntArray, FloatArray, Generic } kind = Kind::Generic;
        std::string str_val;
        std::vector<uint8_t> bytes_val;
        std::vector<int32_t> ints_val;
        std::vector<float> floats_val;
    };

    struct MethodRecord {
        std::string class_name;
        std::string method_name;
        std::string signature;
        std::vector<char> param_types; // 'I', 'Z', 'B', 'S', 'C', 'J', 'F', 'D', 'L', '['
        JniMethodHandler handler;
    };

    JNIEnv env_ptr_ = nullptr;
    JavaVM vm_ptr_ = nullptr;
    std::vector<ObjectRecord*> objects_;
    std::vector<MethodRecord*> methods_;
    std::unordered_map<std::string, jobject> classes_;
    std::unordered_map<std::string, JniMethodHandler> handlers_;
    std::unordered_map<std::string, jmethodID> method_cache_;

    static std::vector<char> parse_param_types(const std::string& sig);
    ObjectRecord* alloc_object(ObjectRecord::Kind kind);
};

} // namespace zen
