// SPDX-License-Identifier: Apache-2.0
/*
 * soft_gk -- the service that checks the lock screen's PIN, pattern or password: android.hardware.gatekeeper.IGatekeeper/default, version 1.
 *
 * On Google's laptop this is done inside the security chip, and Google's service waits for that chip for ever. Here it is ordinary software.
 * Android stores a "handle" for every password and gives it back with every attempt, so nothing has to be remembered:
 *
 *   enroll   makes a handle: a random number (salt) and a signature over salt and password
 *   verify   signs salt and attempt again; if the signature is the same the password was right, and the caller gets an auth token
 *
 * !! Handles made by every earlier version are in use. Their layout, HANDLE_KEY and signature() can never change: people would be locked out
 * !! of their laptops. gatekeeper/test.py checks that with handles made earlier.
 *
 * What it is not: a protection against somebody who can read the disk. The keys are here for all to read, and nothing slows down guessing
 * except Android itself.
 *
 * Built with nothing but a compiler and the system's own libraries (build.sh), so everything used from them is declared here. Formats: AIDL
 * files in hardware/interfaces/{gatekeeper,security,common}/aidl and system/gatekeeper/include/gatekeeper/password_handle.h in AOSP.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ---- libc, liblog, libcrypto ---- */
void *malloc(size_t size);
void free(void *memory);
void *memcpy(void *to, const void *from, size_t size);
void arc4random_buf(void *to, size_t size);
struct timespec { long tv_sec, tv_nsec; };
int clock_gettime(int clock, struct timespec *now);
#define CLOCK_BOOTTIME 7
int __android_log_print(int priority, const char *tag, const char *format, ...);
#define INFO(...) __android_log_print(4, "soft_gk", __VA_ARGS__)
#define ERROR(...) __android_log_print(6, "soft_gk", __VA_ARGS__)
const void *EVP_sha256(void);
uint8_t *HMAC(const void *hash, const void *key, size_t key_size, const uint8_t *data, size_t size, uint8_t *out, unsigned int *out_size);
int CRYPTO_memcmp(const void *a, const void *b, size_t size);

/* ---- libbinder_ndk ---- */
typedef struct AIBinder AIBinder;
typedef struct AIBinder_Class AIBinder_Class;
typedef struct AParcel AParcel;
typedef int32_t status;					/* 0: good */
#define UNKNOWN_TRANSACTION (-74)
AIBinder_Class *AIBinder_Class_define(const char *interface, void *(*create)(void *), void (*destroy)(void *),
				      status (*call)(AIBinder *, uint32_t, const AParcel *, AParcel *));
AIBinder *AIBinder_new(const AIBinder_Class *class, void *args);
void AIBinder_markVintfStability(AIBinder *binder);
int32_t AServiceManager_addService(AIBinder *binder, const char *name);
bool ABinderProcess_setThreadPoolMaxThreadCount(uint32_t threads);
void ABinderProcess_joinThreadPool(void);
status AParcel_readInt32(const AParcel *parcel, int32_t *value);
status AParcel_readInt64(const AParcel *parcel, int64_t *value);
status AParcel_readByteArray(const AParcel *parcel, void *data, bool (*allocate)(void *data, int32_t size, int8_t **out));
status AParcel_writeInt32(AParcel *parcel, int32_t value);
status AParcel_writeInt64(AParcel *parcel, int64_t value);
status AParcel_writeByteArray(AParcel *parcel, const int8_t *bytes, int32_t size);	/* size -1: null */
status AParcel_writeString(AParcel *parcel, const char *text, int32_t length);

/* ---- the formats ---- */
#define INTERFACE "android.hardware.gatekeeper.IGatekeeper"
#define INTERFACE_HASH "d877e8a1608a00fd9068bcd7e69ea480a7ea17f0"	/* of the frozen version 1 */
enum { DELETE_ALL_USERS = 1, DELETE_USER, ENROLL, VERIFY, GET_HASH = 0xfffffe, GET_VERSION = 0xffffff };
enum { RIGHT = 0, WRONG = -1 };						/* IGatekeeper.STATUS_OK, ERROR_GENERAL_FAILURE */
#define TOKEN_FOR_PASSWORD 1						/* HardwareAuthenticatorType.PASSWORD */

#define SHA256_SIZE 32
#define PASSWORD_MAX 256						/* what is longer is cut off */

struct handle {								/* password_handle_t; gatekeeperd refuses any other size */
	uint8_t version;
	uint64_t user;							/* "secure user id": the same as long as the password is only changed */
	uint64_t flags;
	uint64_t salt;
	uint8_t signature[SHA256_SIZE];
	uint8_t hardware_backed;
} __attribute__((packed));

struct signed_token {							/* what KeyMint and the fingerprint services expect to be signed */
	uint8_t version;
	uint64_t challenge, user, authenticator;
	uint32_t type_be;
	uint64_t time_be;
} __attribute__((packed));

/* 31 letters and the zero */
static const uint8_t HANDLE_KEY[32] = "dsrt soft gatekeeper password k";
static const uint8_t TOKEN_KEY[32] = "dsrt soft gatekeeper authtoken ";	/* fingerprint/ has it too */

/* ---- reading and writing ---- */
struct bytes {
	uint8_t *data;
	int32_t size;							/* -1: null */
};

static bool allocate_bytes(void *into, int32_t size, int8_t **out)
{
	struct bytes *bytes = into;

	bytes->size = size;
	bytes->data = size > 0 ? malloc(size) : NULL;
	*out = (int8_t *)bytes->data;
	return bytes->data || size <= 0;
}

static status read_bytes(const AParcel *in, struct bytes *bytes)
{
	return AParcel_readByteArray(in, bytes, allocate_bytes);
}

/*
 * Every answer begins with 0, "no error". What follows it is a parcelable: 1 for "not null", its size, its fields. The size counts itself and the
 * fields, and since all fields but one have a fixed size, it is known before anything is written.
 */
#define INT 4
#define LONG 8
#define ARRAY(size) (INT + ((size) + 3) / 4 * 4)			/* its length, and its bytes up to a multiple of 4 */
#define PARCELABLE(fields) (INT + INT + (fields))

static void answer(AParcel *out)
{
	AParcel_writeInt32(out, 0);
}

static void parcelable(AParcel *out, int32_t fields)
{
	AParcel_writeInt32(out, 1);
	AParcel_writeInt32(out, INT + fields);
}

/* How both responses begin: the verdict, and how many milliseconds to wait before the next attempt (we never ask for that). */
static void response(AParcel *out, bool good, int32_t more_fields)
{
	answer(out);
	parcelable(out, INT + INT + more_fields);
	AParcel_writeInt32(out, good ? RIGHT : WRONG);
	AParcel_writeInt32(out, 0);
}

/* ---- passwords ---- */
static void hmac(const uint8_t key[32], const void *data, size_t size, uint8_t out[SHA256_SIZE])
{
	unsigned int out_size;

	HMAC(EVP_sha256(), key, 32, data, size, out, &out_size);
}

static void signature(uint64_t salt, const struct bytes *password, uint8_t out[SHA256_SIZE])
{
	struct {
		uint64_t salt;
		uint8_t password[PASSWORD_MAX];
	} text = { .salt = salt };
	size_t size = password->size < 0 ? 0 : password->size > PASSWORD_MAX ? PASSWORD_MAX : password->size;

	if (size)
		memcpy(text.password, password->data, size);
	hmac(HANDLE_KEY, &text, sizeof(text.salt) + size, out);
}

/* Is this the password of the stored handle? If so *handle is filled in. */
static bool is_password(const struct bytes *stored, const struct bytes *password, struct handle *handle)
{
	uint8_t expected[SHA256_SIZE];
	struct handle h;

	if (stored->size != sizeof(h))
		return false;
	memcpy(&h, stored->data, sizeof(h));
	signature(h.salt, password, expected);
	if (CRYPTO_memcmp(expected, h.signature, SHA256_SIZE))
		return false;
	*handle = h;
	return true;
}

/* GatekeeperEnrollResponse enroll(int uid, byte[] currentHandle, byte[] currentPassword, byte[] newPassword) */
static status enroll(const AParcel *in, AParcel *out)
{
	struct bytes old_handle = {}, old_password = {}, password = {};
	struct handle handle = {};
	int32_t uid;
	bool replace, good = true;
	status error;

	if ((error = AParcel_readInt32(in, &uid)) || (error = read_bytes(in, &old_handle)) || (error = read_bytes(in, &old_password)) ||
	    (error = read_bytes(in, &password)))
		goto done;

	/* A new password for the same person needs the old one, and keeps the user id, which their encryption keys are bound to. */
	replace = old_handle.size > 0;
	if (replace)
		good = is_password(&old_handle, &old_password, &handle);
	else
		arc4random_buf(&handle.user, sizeof(handle.user));
	if (good) {
		handle.version = 2;
		handle.flags = 0;
		handle.hardware_backed = 1;				/* gatekeeperd would store a second, weaker handle otherwise */
		arc4random_buf(&handle.salt, sizeof(handle.salt));
		signature(handle.salt, &password, handle.signature);
	}
	INFO("enroll user %d, %s password: %s", uid, replace ? "another" : "first", good ? "done" : "the old one is wrong");

	response(out, good, LONG + ARRAY(good ? sizeof(handle) : 0));
	AParcel_writeInt64(out, good ? handle.user : 0);
	AParcel_writeByteArray(out, good ? (const int8_t *)&handle : NULL, good ? (int32_t)sizeof(handle) : -1);
done:
	free(old_handle.data);
	free(old_password.data);
	free(password.data);
	return error;
}

/* GatekeeperVerifyResponse verify(int uid, long challenge, byte[] handle, byte[] password) */
static status verify(const AParcel *in, AParcel *out)
{
	struct bytes stored = {}, password = {};
	struct handle handle = {};
	uint8_t mac[SHA256_SIZE] = {};
	int32_t uid, mac_size, token;
	int64_t challenge, now_ms = 0;
	bool good;
	status error;

	if ((error = AParcel_readInt32(in, &uid)) || (error = AParcel_readInt64(in, &challenge)) || (error = read_bytes(in, &stored)) ||
	    (error = read_bytes(in, &password)))
		goto done;

	good = is_password(&stored, &password, &handle);
	INFO("verify user %d: %s", uid, good ? "right" : "wrong");
	if (good) {
		struct timespec now;
		struct signed_token text = { .challenge = challenge, .user = handle.user };

		clock_gettime(CLOCK_BOOTTIME, &now);
		now_ms = now.tv_sec * 1000 + now.tv_nsec / 1000000;
		text.type_be = __builtin_bswap32(TOKEN_FOR_PASSWORD);
		text.time_be = __builtin_bswap64(now_ms);
		/* With our own key, because the key KeyMint shares with a real Gatekeeper is not known here. */
		hmac(TOKEN_KEY, &text, sizeof(text), mac);
	}

	/* The response holds a HardwareAuthToken, and that holds a Timestamp. After a wrong password there is nothing in them. */
	mac_size = good ? SHA256_SIZE : 0;
	token = 3 * LONG + INT + PARCELABLE(LONG) + ARRAY(mac_size);
	response(out, good, PARCELABLE(token));
	parcelable(out, token);
	AParcel_writeInt64(out, good ? challenge : 0);
	AParcel_writeInt64(out, handle.user);
	AParcel_writeInt64(out, 0);					/* authenticator: none, this was a password */
	AParcel_writeInt32(out, good ? TOKEN_FOR_PASSWORD : 0);
	parcelable(out, LONG);
	AParcel_writeInt64(out, now_ms);
	AParcel_writeByteArray(out, (const int8_t *)mac, mac_size);
done:
	free(stored.data);
	free(password.data);
	return error;
}

/* ---- the service ---- */
static status call(AIBinder *binder, uint32_t what, const AParcel *in, AParcel *out)
{
	(void)binder;
	switch (what) {
	case ENROLL:
		return enroll(in, out);
	case VERIFY:
		return verify(in, out);
	case DELETE_USER:						/* there is nothing stored that could be deleted */
	case DELETE_ALL_USERS:
		answer(out);
		return 0;
	case GET_VERSION:
		answer(out);
		return AParcel_writeInt32(out, 1);
	case GET_HASH:
		answer(out);
		return AParcel_writeString(out, INTERFACE_HASH, sizeof(INTERFACE_HASH) - 1);
	}
	return UNKNOWN_TRANSACTION;
}

static void *create(void *args)
{
	return args;
}

static void destroy(void *data)
{
	(void)data;
}

int main(void)
{
	AIBinder *service;
	int32_t error;

	ABinderProcess_setThreadPoolMaxThreadCount(0);			/* one call at a time */
	service = AIBinder_new(AIBinder_Class_define(INTERFACE, create, destroy, call), NULL);
	AIBinder_markVintfStability(service);
	error = AServiceManager_addService(service, INTERFACE "/default");
	if (error) {
		ERROR("servicemanager refused %s: %d", INTERFACE "/default", error);
		return 1;
	}
	INFO("%s is there", INTERFACE "/default");
	ABinderProcess_joinThreadPool();
	return 0;
}

#ifdef __ANDROID__
/* What crtbegin.o does in a normal build: give bionic the raw arguments the kernel left on the stack. */
struct constructors {
	void (**preinit)(void), (**init)(void), (**fini)(void);
	size_t preinit_count, init_count, fini_count;
};
void __libc_init(void *stack, void (*unused)(void), int (*main)(void), const struct constructors *constructors) __attribute__((noreturn));

__attribute__((used, noreturn)) static void start(void *stack)
{
	static const struct constructors none;

	__libc_init(stack, NULL, main, &none);
}

__attribute__((naked, noreturn, visibility("default"))) void _start(void)
{
	__asm__("xor %ebp, %ebp\n\tmov %rsp, %rdi\n\tand $-16, %rsp\n\tcall start\n\thlt");
}
#endif
