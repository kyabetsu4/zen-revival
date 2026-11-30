#include "zen/jni_env.h"

#include <cstdio>
#include <cstring>

namespace zen {

// Standard JNIEnv* points to a pointer to a table of 236 function pointers.
// We place FakeJNIEnv* right after the vtable pointer so JNI functions can recover `this`.
struct JNINativeInterface_ {
    void* slots[236];
};

struct JNIInvokeInterface_ {
    void* reserved0;
    void* reserved1;
    void* reserved2;
    jint (*DestroyJavaVM)(JavaVM*);
    jint (*AttachCurrentThread)(JavaVM*, JNIEnv**, void*);
    jint (*DetachCurrentThread)(JavaVM*);
    jint (*GetEnv)(JavaVM*, void**, jint);
    jint (*AttachCurrentThreadAsDaemon)(JavaVM*, JNIEnv**, void*);
};

namespace {

// Wrapper layout: env_ptr_ is the first field of FakeJNIEnv, or we store a static/TLS pointer.
// For clean multi-instance safety, we pass &holder.vtable as JNIEnv* where holder stores owner.
struct JniEnvBridge {
    const JNINativeInterface_* functions;
    FakeJNIEnv* owner;
};

FakeJNIEnv* g_active_env = nullptr;

inline FakeJNIEnv* to_fake(JNIEnv* env) {
    (void)env;
    return g_active_env;
}

jint jni_GetVersion(JNIEnv*) { return 0x00010006; } // JNI_VERSION_1_6

jclass jni_FindClass(JNIEnv* env, const char* name) {
    return to_fake(env)->find_class(name);
}

jboolean jni_ExceptionCheck(JNIEnv*) { return 0; }
jthrowable jni_ExceptionOccurred(JNIEnv*) { return nullptr; }
void jni_ExceptionDescribe(JNIEnv*) {}
void jni_ExceptionClear(JNIEnv*) {}

jobject jni_NewGlobalRef(JNIEnv* env, jobject obj) {
    return to_fake(env)->new_global_ref(obj);
}
void jni_DeleteGlobalRef(JNIEnv* env, jobject obj) {
    to_fake(env)->delete_global_ref(obj);
}
void jni_DeleteLocalRef(JNIEnv* env, jobject obj) {
    to_fake(env)->delete_local_ref(obj);
}

jclass jni_GetObjectClass(JNIEnv*, jobject obj) { return obj; }

jmethodID jni_GetMethodID(JNIEnv* env, jclass cls, const char* name, const char* sig) {
    return to_fake(env)->get_method_id(cls, name, sig);
}

// Call*Method / CallStatic*Method families
#define DEFINE_CALL_FAMILY(Suffix, RetType, Field)                                      \
    RetType jni_Call##Suffix##MethodV(JNIEnv* env, jobject, jmethodID mid, va_list ap) { \
        return to_fake(env)->invoke_method_v(mid, ap).Field;                            \
    }                                                                                   \
    RetType jni_Call##Suffix##MethodA(JNIEnv* env, jobject, jmethodID mid, const jvalue* a) { \
        return to_fake(env)->invoke_method_a(mid, a).Field;                             \
    }                                                                                   \
    RetType jni_Call##Suffix##Method(JNIEnv* env, jobject obj, jmethodID mid, ...) {    \
        va_list ap;                                                                     \
        va_start(ap, mid);                                                              \
        RetType r = jni_Call##Suffix##MethodV(env, obj, mid, ap);                       \
        va_end(ap);                                                                     \
        return r;                                                                       \
    }

DEFINE_CALL_FAMILY(Object, jobject, l)
DEFINE_CALL_FAMILY(Boolean, jboolean, z)
DEFINE_CALL_FAMILY(Byte, jbyte, b)
DEFINE_CALL_FAMILY(Char, jchar, c)
DEFINE_CALL_FAMILY(Short, jshort, s)
DEFINE_CALL_FAMILY(Int, jint, i)
DEFINE_CALL_FAMILY(Long, jlong, j)
DEFINE_CALL_FAMILY(Float, jfloat, f)
DEFINE_CALL_FAMILY(Double, jdouble, d)

void jni_CallVoidMethodV(JNIEnv* env, jobject, jmethodID mid, va_list ap) {
    to_fake(env)->invoke_method_v(mid, ap);
}
void jni_CallVoidMethodA(JNIEnv* env, jobject, jmethodID mid, const jvalue* a) {
    to_fake(env)->invoke_method_a(mid, a);
}
void jni_CallVoidMethod(JNIEnv* env, jobject obj, jmethodID mid, ...) {
    va_list ap;
    va_start(ap, mid);
    jni_CallVoidMethodV(env, obj, mid, ap);
    va_end(ap);
}

// String functions
jstring jni_NewStringUTF(JNIEnv* env, const char* utf) {
    return to_fake(env)->new_string_utf(utf ? utf : "");
}
jsize jni_GetStringUTFLength(JNIEnv* env, jstring s) {
    return to_fake(env)->get_string_length(s);
}
const char* jni_GetStringUTFChars(JNIEnv* env, jstring s, jboolean* isCopy) {
    if (isCopy) *isCopy = 0;
    return to_fake(env)->get_string_chars(s);
}
void jni_ReleaseStringUTFChars(JNIEnv*, jstring, const char*) {}

// Array functions
jsize jni_GetArrayLength(JNIEnv* env, jarray arr) {
    return to_fake(env)->get_array_length(arr);
}
jbyteArray jni_NewByteArray(JNIEnv* env, jsize len) {
    std::vector<uint8_t> zeros(len > 0 ? static_cast<size_t>(len) : 0, 0);
    return to_fake(env)->new_byte_array(zeros);
}
jbyte* jni_GetByteArrayElements(JNIEnv* env, jbyteArray arr, jboolean* isCopy) {
    if (isCopy) *isCopy = 0;
    return to_fake(env)->get_byte_array_elements(arr);
}
void jni_ReleaseByteArrayElements(JNIEnv*, jbyteArray, jbyte*, jint) {}
void jni_GetByteArrayRegion(JNIEnv* env, jbyteArray arr, jsize start, jsize len, jbyte* buf) {
    to_fake(env)->get_byte_array_region(arr, start, len, buf);
}
void jni_SetByteArrayRegion(JNIEnv* env, jbyteArray arr, jsize start, jsize len, const jbyte* buf) {
    to_fake(env)->set_byte_array_region(arr, start, len, buf);
}
jarray jni_NewIntArray(JNIEnv* env, jsize len) {
    std::vector<int32_t> zeros(len > 0 ? static_cast<size_t>(len) : 0, 0);
    return to_fake(env)->new_int_array(zeros.data(), zeros.size());
}
jint* jni_GetIntArrayElements(JNIEnv* env, jarray arr, jboolean* isCopy) {
    if (isCopy) *isCopy = 0;
    return to_fake(env)->get_int_array_elements(arr);
}
void jni_ReleaseIntArrayElements(JNIEnv*, jarray, jint*, jint) {}
jarray jni_NewFloatArray(JNIEnv* env, jsize len) {
    std::vector<float> zeros(len > 0 ? static_cast<size_t>(len) : 0, 0.0f);
    return to_fake(env)->new_float_array(zeros.data(), zeros.size());
}
jfloat* jni_GetFloatArrayElements(JNIEnv* env, jarray arr, jboolean* isCopy) {
    if (isCopy) *isCopy = 0;
    return to_fake(env)->get_float_array_elements(arr);
}
void jni_ReleaseFloatArrayElements(JNIEnv*, jarray, jfloat*, jint) {}

void* jni_GetPrimitiveArrayCritical(JNIEnv* env, jarray arr, jboolean* isCopy) {
    if (isCopy) *isCopy = 0;
    return to_fake(env)->get_byte_array_elements(arr);
}
void jni_ReleasePrimitiveArrayCritical(JNIEnv*, jarray, void*, jint) {}

jint vm_DestroyJavaVM(JavaVM*) { return 0; }
jint vm_AttachCurrentThread(JavaVM*, JNIEnv** p_env, void*) {
    if (p_env && g_active_env) *p_env = g_active_env->env_ptr();
    return 0;
}
jint vm_DetachCurrentThread(JavaVM*) { return 0; }
jint vm_GetEnv(JavaVM*, void** p_env, jint) {
    if (p_env && g_active_env) *p_env = g_active_env->env_ptr();
    return 0;
}

const JNIInvokeInterface_ g_vm_vtable = {
    nullptr, nullptr, nullptr,
    vm_DestroyJavaVM,
    vm_AttachCurrentThread,
    vm_DetachCurrentThread,
    vm_GetEnv,
    vm_AttachCurrentThread,
};

jint jni_GetJavaVM(JNIEnv*, JavaVM** vm) {
    if (vm && g_active_env) *vm = g_active_env->vm_ptr();
    return 0;
}

void* jni_unimplemented_stub() {
    std::fprintf(stderr, "[FakeJNI] WARNING: Unimplemented JNIEnv function called!\n");
    return nullptr;
}

jobject jni_GetFieldID(JNIEnv*, jclass, const char*, const char*) {
    return reinterpret_cast<jobject>(1);
}
jobject jni_GetObjectField(JNIEnv* env, jobject, jobject) {
    // Return a 1-element dummy object/array handle so PackageInfo.signatures works cleanly
    return to_fake(env)->find_class("android/content/pm/Signature");
}
jobject jni_GetObjectArrayElement(JNIEnv* env, jarray, jsize) {
    return to_fake(env)->find_class("android/content/pm/Signature");
}
void jni_GetIntArrayRegion(JNIEnv* env, jarray arr, jsize start, jsize len, jint* buf) {
    jint* src = to_fake(env)->get_int_array_elements(arr);
    if (src && buf && len > 0) std::memcpy(buf, src + start, static_cast<size_t>(len) * sizeof(jint));
}
void jni_GetFloatArrayRegion(JNIEnv* env, jarray arr, jsize start, jsize len, jfloat* buf) {
    jfloat* src = to_fake(env)->get_float_array_elements(arr);
    if (src && buf && len > 0) std::memcpy(buf, src + start, static_cast<size_t>(len) * sizeof(jfloat));
}

JNINativeInterface_ build_vtable() {
    JNINativeInterface_ t{};
    for (auto& s : t.slots) s = reinterpret_cast<void*>(jni_unimplemented_stub);

    t.slots[4] = reinterpret_cast<void*>(jni_GetVersion);
    t.slots[6] = reinterpret_cast<void*>(jni_FindClass);
    t.slots[15] = reinterpret_cast<void*>(jni_ExceptionOccurred);
    t.slots[16] = reinterpret_cast<void*>(jni_ExceptionDescribe);
    t.slots[17] = reinterpret_cast<void*>(jni_ExceptionClear);
    t.slots[21] = reinterpret_cast<void*>(jni_NewGlobalRef);
    t.slots[22] = reinterpret_cast<void*>(jni_DeleteGlobalRef);
    t.slots[23] = reinterpret_cast<void*>(jni_DeleteLocalRef);
    t.slots[31] = reinterpret_cast<void*>(jni_GetObjectClass);
    t.slots[33] = reinterpret_cast<void*>(jni_GetMethodID);

    // Instance Call*Method (34..63) and Static CallStatic*Method (114..143)
    auto wire_calls = [&](int base) {
        t.slots[base + 0] = reinterpret_cast<void*>(jni_CallObjectMethod);
        t.slots[base + 1] = reinterpret_cast<void*>(jni_CallObjectMethodV);
        t.slots[base + 2] = reinterpret_cast<void*>(jni_CallObjectMethodA);
        t.slots[base + 3] = reinterpret_cast<void*>(jni_CallBooleanMethod);
        t.slots[base + 4] = reinterpret_cast<void*>(jni_CallBooleanMethodV);
        t.slots[base + 5] = reinterpret_cast<void*>(jni_CallBooleanMethodA);
        t.slots[base + 6] = reinterpret_cast<void*>(jni_CallByteMethod);
        t.slots[base + 7] = reinterpret_cast<void*>(jni_CallByteMethodV);
        t.slots[base + 8] = reinterpret_cast<void*>(jni_CallByteMethodA);
        t.slots[base + 9] = reinterpret_cast<void*>(jni_CallCharMethod);
        t.slots[base + 10] = reinterpret_cast<void*>(jni_CallCharMethodV);
        t.slots[base + 11] = reinterpret_cast<void*>(jni_CallCharMethodA);
        t.slots[base + 12] = reinterpret_cast<void*>(jni_CallShortMethod);
        t.slots[base + 13] = reinterpret_cast<void*>(jni_CallShortMethodV);
        t.slots[base + 14] = reinterpret_cast<void*>(jni_CallShortMethodA);
        t.slots[base + 15] = reinterpret_cast<void*>(jni_CallIntMethod);
        t.slots[base + 16] = reinterpret_cast<void*>(jni_CallIntMethodV);
        t.slots[base + 17] = reinterpret_cast<void*>(jni_CallIntMethodA);
        t.slots[base + 18] = reinterpret_cast<void*>(jni_CallLongMethod);
        t.slots[base + 19] = reinterpret_cast<void*>(jni_CallLongMethodV);
        t.slots[base + 20] = reinterpret_cast<void*>(jni_CallLongMethodA);
        t.slots[base + 21] = reinterpret_cast<void*>(jni_CallFloatMethod);
        t.slots[base + 22] = reinterpret_cast<void*>(jni_CallFloatMethodV);
        t.slots[base + 23] = reinterpret_cast<void*>(jni_CallFloatMethodA);
        t.slots[base + 24] = reinterpret_cast<void*>(jni_CallDoubleMethod);
        t.slots[base + 25] = reinterpret_cast<void*>(jni_CallDoubleMethodV);
        t.slots[base + 26] = reinterpret_cast<void*>(jni_CallDoubleMethodA);
        t.slots[base + 27] = reinterpret_cast<void*>(jni_CallVoidMethod);
        t.slots[base + 28] = reinterpret_cast<void*>(jni_CallVoidMethodV);
        t.slots[base + 29] = reinterpret_cast<void*>(jni_CallVoidMethodA);
    };
    wire_calls(34);
    t.slots[94] = reinterpret_cast<void*>(jni_GetFieldID);
    t.slots[95] = reinterpret_cast<void*>(jni_GetObjectField);
    t.slots[113] = reinterpret_cast<void*>(jni_GetMethodID); // GetStaticMethodID
    wire_calls(114);
    t.slots[144] = reinterpret_cast<void*>(jni_GetFieldID);      // GetStaticFieldID
    t.slots[145] = reinterpret_cast<void*>(jni_GetObjectField);  // GetStaticObjectField

    // Strings
    t.slots[164] = reinterpret_cast<void*>(jni_GetStringUTFLength); // GetStringLength
    t.slots[167] = reinterpret_cast<void*>(jni_NewStringUTF);
    t.slots[168] = reinterpret_cast<void*>(jni_GetStringUTFLength);
    t.slots[169] = reinterpret_cast<void*>(jni_GetStringUTFChars);
    t.slots[170] = reinterpret_cast<void*>(jni_ReleaseStringUTFChars);

    // Arrays
    t.slots[171] = reinterpret_cast<void*>(jni_GetArrayLength);
    t.slots[173] = reinterpret_cast<void*>(jni_GetObjectArrayElement);
    t.slots[176] = reinterpret_cast<void*>(jni_NewByteArray);
    t.slots[179] = reinterpret_cast<void*>(jni_NewIntArray);
    t.slots[181] = reinterpret_cast<void*>(jni_NewFloatArray);
    t.slots[184] = reinterpret_cast<void*>(jni_GetByteArrayElements);
    t.slots[187] = reinterpret_cast<void*>(jni_GetIntArrayElements);
    t.slots[189] = reinterpret_cast<void*>(jni_GetFloatArrayElements);
    t.slots[192] = reinterpret_cast<void*>(jni_ReleaseByteArrayElements);
    t.slots[195] = reinterpret_cast<void*>(jni_ReleaseIntArrayElements);
    t.slots[197] = reinterpret_cast<void*>(jni_ReleaseFloatArrayElements);
    t.slots[200] = reinterpret_cast<void*>(jni_GetByteArrayRegion);
    t.slots[203] = reinterpret_cast<void*>(jni_GetIntArrayRegion);
    t.slots[205] = reinterpret_cast<void*>(jni_GetFloatArrayRegion);
    t.slots[208] = reinterpret_cast<void*>(jni_SetByteArrayRegion);
    t.slots[219] = reinterpret_cast<void*>(jni_GetJavaVM);
    t.slots[222] = reinterpret_cast<void*>(jni_GetPrimitiveArrayCritical);
    t.slots[223] = reinterpret_cast<void*>(jni_ReleasePrimitiveArrayCritical);
    t.slots[228] = reinterpret_cast<void*>(jni_ExceptionCheck);

    return t;
}

const JNINativeInterface_ g_vtable = build_vtable();

} // namespace

FakeJNIEnv::FakeJNIEnv() {
    env_ptr_ = &g_vtable;
    vm_ptr_ = &g_vm_vtable;
    g_active_env = this;
}

FakeJNIEnv::~FakeJNIEnv() {
    if (g_active_env == this) g_active_env = nullptr;
    for (auto* o : objects_) delete o;
    for (auto* m : methods_) delete m;
}

FakeJNIEnv::ObjectRecord* FakeJNIEnv::alloc_object(ObjectRecord::Kind kind) {
    auto* rec = new ObjectRecord();
    rec->kind = kind;
    objects_.push_back(rec);
    return rec;
}

void FakeJNIEnv::register_method(const std::string& class_name,
                                 const std::string& method_name,
                                 const std::string& signature,
                                 JniMethodHandler handler) {
    std::string key = class_name + "::" + method_name + "::" + signature;
    handlers_[key] = std::move(handler);
}

jstring FakeJNIEnv::new_string_utf(const std::string& s) {
    auto* rec = alloc_object(ObjectRecord::Kind::String);
    rec->str_val = s;
    return reinterpret_cast<jstring>(rec);
}

std::string FakeJNIEnv::get_string_utf(jstring s) const {
    if (!s) return {};
    const auto* rec = reinterpret_cast<const ObjectRecord*>(s);
    return rec->str_val;
}

jbyteArray FakeJNIEnv::new_byte_array(const uint8_t* data, size_t len) {
    auto* rec = alloc_object(ObjectRecord::Kind::ByteArray);
    if (data && len > 0) {
        rec->bytes_val.assign(data, data + len);
    }
    return reinterpret_cast<jbyteArray>(rec);
}

jbyteArray FakeJNIEnv::new_byte_array(const std::vector<uint8_t>& data) {
    return new_byte_array(data.data(), data.size());
}

std::vector<uint8_t> FakeJNIEnv::get_byte_array(jbyteArray arr) const {
    if (!arr) return {};
    const auto* rec = reinterpret_cast<const ObjectRecord*>(arr);
    return rec->bytes_val;
}

jarray FakeJNIEnv::new_int_array(const int32_t* data, size_t len) {
    auto* rec = alloc_object(ObjectRecord::Kind::IntArray);
    if (data && len > 0) rec->ints_val.assign(data, data + len);
    return reinterpret_cast<jarray>(rec);
}

jint* FakeJNIEnv::get_int_array_elements(jarray arr) {
    if (!arr) return nullptr;
    auto* rec = reinterpret_cast<ObjectRecord*>(arr);
    if (rec->ints_val.empty()) rec->ints_val.resize(1, 0);
    return rec->ints_val.data();
}

jarray FakeJNIEnv::new_float_array(const float* data, size_t len) {
    auto* rec = alloc_object(ObjectRecord::Kind::FloatArray);
    if (data && len > 0) rec->floats_val.assign(data, data + len);
    return reinterpret_cast<jarray>(rec);
}

jfloat* FakeJNIEnv::get_float_array_elements(jarray arr) {
    if (!arr) return nullptr;
    auto* rec = reinterpret_cast<ObjectRecord*>(arr);
    if (rec->floats_val.empty()) rec->floats_val.resize(2, 0.0f);
    return rec->floats_val.data();
}

jclass FakeJNIEnv::find_class(const char* name) {
    std::string n = name ? name : "";
    auto it = classes_.find(n);
    if (it != classes_.end()) return it->second;
    auto* rec = alloc_object(ObjectRecord::Kind::Class);
    rec->str_val = n;
    jclass cls = reinterpret_cast<jclass>(rec);
    classes_[n] = cls;
    std::fprintf(stderr, "[FakeJNI] FindClass(%s)\n", n.c_str());
    return cls;
}

std::vector<char> FakeJNIEnv::parse_param_types(const std::string& sig) {
    std::vector<char> types;
    size_t i = sig.find('(');
    if (i == std::string::npos) return types;
    ++i;
    while (i < sig.size() && sig[i] != ')') {
        char c = sig[i];
        if (c == 'L') {
            types.push_back('L');
            size_t semi = sig.find(';', i);
            if (semi == std::string::npos) break;
            i = semi + 1;
        } else if (c == '[') {
            types.push_back('[');
            while (i < sig.size() && sig[i] == '[') ++i;
            if (i < sig.size() && sig[i] == 'L') {
                size_t semi = sig.find(';', i);
                if (semi == std::string::npos) break;
                i = semi + 1;
            } else {
                ++i;
            }
        } else {
            types.push_back(c);
            ++i;
        }
    }
    return types;
}

jmethodID FakeJNIEnv::get_method_id(jclass cls, const char* name, const char* sig) {
    std::string cls_name = cls ? reinterpret_cast<ObjectRecord*>(cls)->str_val : "";
    std::string m_name = name ? name : "";
    std::string m_sig = sig ? sig : "";
    std::string key = cls_name + "::" + m_name + "::" + m_sig;

    auto cached = method_cache_.find(key);
    if (cached != method_cache_.end()) return cached->second;

    auto* rec = new MethodRecord();
    rec->class_name = cls_name;
    rec->method_name = m_name;
    rec->signature = m_sig;
    rec->param_types = parse_param_types(m_sig);
    auto h = handlers_.find(key);
    if (h != handlers_.end()) {
        rec->handler = h->second;
    } else {
        std::fprintf(stderr, "[FakeJNI] Unregistered method (will stub): %s\n", key.c_str());
    }
    methods_.push_back(rec);
    auto mid = reinterpret_cast<jmethodID>(rec);
    method_cache_[key] = mid;
    return mid;
}

jvalue FakeJNIEnv::invoke_method_v(jmethodID mid, va_list ap) {
    jvalue zero{};
    if (!mid) return zero;
    auto* rec = reinterpret_cast<MethodRecord*>(mid);
    std::vector<jvalue> args;
    args.reserve(rec->param_types.size());

    for (char t : rec->param_types) {
        jvalue v{};
        switch (t) {
            case 'Z': v.z = static_cast<jboolean>(va_arg(ap, int)); break;
            case 'B': v.b = static_cast<jbyte>(va_arg(ap, int)); break;
            case 'C': v.c = static_cast<jchar>(va_arg(ap, int)); break;
            case 'S': v.s = static_cast<jshort>(va_arg(ap, int)); break;
            case 'I': v.i = va_arg(ap, jint); break;
            case 'J': v.j = va_arg(ap, jlong); break;
            case 'F': v.f = static_cast<jfloat>(va_arg(ap, double)); break;
            case 'D': v.d = va_arg(ap, jdouble); break;
            case 'L':
            case '[': v.l = va_arg(ap, jobject); break;
            default: break;
        }
        args.push_back(v);
    }

    if (rec->handler) {
        return rec->handler(*this, args);
    }
    return zero;
}

jvalue FakeJNIEnv::invoke_method_a(jmethodID mid, const jvalue* a) {
    jvalue zero{};
    if (!mid) return zero;
    auto* rec = reinterpret_cast<MethodRecord*>(mid);
    std::vector<jvalue> args;
    if (a && !rec->param_types.empty()) {
        args.assign(a, a + rec->param_types.size());
    }
    if (rec->handler) {
        return rec->handler(*this, args);
    }
    return zero;
}

const char* FakeJNIEnv::get_string_chars(jstring s) {
    if (!s) return "";
    return reinterpret_cast<ObjectRecord*>(s)->str_val.c_str();
}

jsize FakeJNIEnv::get_string_length(jstring s) const {
    if (!s) return 0;
    return static_cast<jsize>(reinterpret_cast<const ObjectRecord*>(s)->str_val.size());
}

jsize FakeJNIEnv::get_array_length(jarray arr) const {
    if (!arr) return 0;
    const auto* rec = reinterpret_cast<const ObjectRecord*>(arr);
    switch (rec->kind) {
        case ObjectRecord::Kind::ByteArray:  return static_cast<jsize>(rec->bytes_val.size());
        case ObjectRecord::Kind::IntArray:   return static_cast<jsize>(rec->ints_val.size());
        case ObjectRecord::Kind::FloatArray: return static_cast<jsize>(rec->floats_val.size());
        case ObjectRecord::Kind::Class:      return 1; // e.g. PackageInfo.signatures dummy
        default:                             return 0;
    }
}

jbyte* FakeJNIEnv::get_byte_array_elements(jbyteArray arr) {
    if (!arr) return nullptr;
    auto* rec = reinterpret_cast<ObjectRecord*>(arr);
    return rec->bytes_val.empty() ? nullptr : reinterpret_cast<jbyte*>(rec->bytes_val.data());
}

void FakeJNIEnv::get_byte_array_region(jbyteArray arr, jsize start, jsize len, jbyte* buf) const {
    if (!arr || !buf || start < 0 || len <= 0) return;
    const auto* rec = reinterpret_cast<const ObjectRecord*>(arr);
    if (static_cast<size_t>(start + len) > rec->bytes_val.size()) return;
    std::memcpy(buf, rec->bytes_val.data() + start, static_cast<size_t>(len));
}

void FakeJNIEnv::set_byte_array_region(jbyteArray arr, jsize start, jsize len, const jbyte* buf) {
    if (!arr || !buf || start < 0 || len <= 0) return;
    auto* rec = reinterpret_cast<ObjectRecord*>(arr);
    if (static_cast<size_t>(start + len) > rec->bytes_val.size()) return;
    std::memcpy(rec->bytes_val.data() + start, buf, static_cast<size_t>(len));
}

jobject FakeJNIEnv::new_global_ref(jobject obj) { return obj; }
void FakeJNIEnv::delete_local_ref(jobject) {}
void FakeJNIEnv::delete_global_ref(jobject) {}

} // namespace zen
