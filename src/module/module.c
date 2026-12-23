/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The functions of PKCS#11 2.40: their arguments and return values, and which
 * may follow which.
 */
#include "token.h"

#include <stdlib.h>
#include <string.h>

#define EXPORT __attribute__((visibility("default")))
#define COUNT(array) (sizeof(array) / sizeof *(array))

enum { SLOT = 0 };
#define MANUFACTURER "vTOKEN for Linux (unofficial)"

static const CK_VERSION library_version = { VTOKEN_VERSION_MAJOR, VTOKEN_VERSION_MINOR };

/* Text in PKCS#11 has a fixed size and is filled up with blanks. */
#define SET_TEXT(field, text) set_text(field, sizeof(field), text)
static void set_text(CK_UTF8CHAR *field, size_t size, const char *text)
{
    memset(field, ' ', size);
    memcpy(field, text, strnlen(text, size));
}

/* token_enter() for functions with a session. */
static CK_RV enter_session(CK_SESSION_HANDLE handle, struct session **session)
{
    const CK_RV rv = token_enter();
    if (rv != CKR_OK)
        return rv;
    *session = token_find_session(handle);
    return *session ? CKR_OK : token_leave(CKR_SESSION_HANDLE_INVALID);
}

/* Library */

CK_RV C_Initialize(CK_VOID_PTR arguments)
{
    const CK_C_INITIALIZE_ARGS *args = arguments;
    if (args) {
        const int callbacks = !!args->CreateMutex + !!args->DestroyMutex + !!args->LockMutex + !!args->UnlockMutex;
        if (args->pReserved || (callbacks != 0 && callbacks != 4))
            return CKR_ARGUMENTS_BAD;
        /* This library can lock with pthreads only. */
        if (callbacks == 4 && !(args->flags & CKF_OS_LOCKING_OK))
            return CKR_CANT_LOCK;
    }
    return token_initialize();
}

CK_RV C_Finalize(CK_VOID_PTR reserved)
{
    return reserved ? CKR_ARGUMENTS_BAD : token_finalize();
}

CK_RV C_GetInfo(CK_INFO_PTR info)
{
    const CK_RV rv = token_enter();
    if (rv != CKR_OK)
        return rv;
    if (!info)
        return token_leave(CKR_ARGUMENTS_BAD);
    *info = (CK_INFO){ .cryptokiVersion = { 2, 40 }, .libraryVersion = library_version };
    SET_TEXT(info->manufacturerID, MANUFACTURER);
    SET_TEXT(info->libraryDescription, "Paperless vToken PKCS#11 module");
    return token_leave(CKR_OK);
}

/* Slot and token */

CK_RV C_GetSlotList(CK_BBOOL with_token, CK_SLOT_ID_PTR slots, CK_ULONG_PTR count)
{
    CK_RV rv = token_enter();
    if (rv != CKR_OK)
        return rv;
    if (!count)
        return token_leave(CKR_ARGUMENTS_BAD);
    if (with_token) {
        rv = token_refresh();
        if (rv != CKR_OK)
            return token_leave(rv);
    }
    const CK_ULONG size = *count;
    *count = with_token && !token.present ? 0 : 1;
    if (!slots)
        return token_leave(CKR_OK);
    if (size < *count)
        return token_leave(CKR_BUFFER_TOO_SMALL);
    if (*count > 0)
        slots[0] = SLOT;
    return token_leave(CKR_OK);
}

CK_RV C_GetSlotInfo(CK_SLOT_ID slot, CK_SLOT_INFO_PTR info)
{
    CK_RV rv = token_enter();
    if (rv != CKR_OK)
        return rv;
    if (slot != SLOT)
        return token_leave(CKR_SLOT_ID_INVALID);
    if (!info)
        return token_leave(CKR_ARGUMENTS_BAD);
    rv = token_refresh();
    if (rv != CKR_OK)
        return token_leave(rv);
    *info = (CK_SLOT_INFO){ .flags = CKF_REMOVABLE_DEVICE | (token.present ? CKF_TOKEN_PRESENT : 0),
                            .firmwareVersion = library_version };
    SET_TEXT(info->slotDescription, "vTOKEN for Linux");
    SET_TEXT(info->manufacturerID, MANUFACTURER);
    return token_leave(CKR_OK);
}

CK_RV C_GetTokenInfo(CK_SLOT_ID slot, CK_TOKEN_INFO_PTR info)
{
    CK_RV rv = token_enter();
    if (rv != CKR_OK)
        return rv;
    if (slot != SLOT)
        return token_leave(CKR_SLOT_ID_INVALID);
    if (!info)
        return token_leave(CKR_ARGUMENTS_BAD);
    rv = token_refresh();
    if (rv != CKR_OK)
        return token_leave(rv);
    if (!token.present)
        return token_leave(CKR_TOKEN_NOT_PRESENT);
    *info = (CK_TOKEN_INFO){
        /* There is no PIN. The protected path keeps programs from asking for one. */
        .flags = CKF_TOKEN_INITIALIZED | CKF_USER_PIN_INITIALIZED | CKF_PROTECTED_AUTHENTICATION_PATH
               | CKF_WRITE_PROTECTED,
        .ulMaxSessionCount = CK_EFFECTIVELY_INFINITE,
        .ulMaxRwSessionCount = CK_EFFECTIVELY_INFINITE,
        .ulTotalPublicMemory = CK_UNAVAILABLE_INFORMATION,
        .ulFreePublicMemory = CK_UNAVAILABLE_INFORMATION,
        .ulTotalPrivateMemory = CK_UNAVAILABLE_INFORMATION,
        .ulFreePrivateMemory = CK_UNAVAILABLE_INFORMATION,
        .firmwareVersion = library_version,
    };
    for (const struct session *session = token.sessions; session; session = session->next) {
        info->ulSessionCount++;
        info->ulRwSessionCount += session->writable;
    }
    SET_TEXT(info->label, VTK_TOKEN_LABEL);
    SET_TEXT(info->manufacturerID, MANUFACTURER);
    SET_TEXT(info->model, "vToken");
    SET_TEXT(info->serialNumber, "1");
    SET_TEXT(info->utcTime, "");
    return token_leave(CKR_OK);
}

static const CK_MECHANISM_TYPE mechanisms[] = { CKM_RSA_PKCS, CKM_RSA_PKCS_PSS };

CK_RV C_GetMechanismList(CK_SLOT_ID slot, CK_MECHANISM_TYPE_PTR list, CK_ULONG_PTR count)
{
    const CK_RV rv = token_enter();
    if (rv != CKR_OK)
        return rv;
    if (slot != SLOT)
        return token_leave(CKR_SLOT_ID_INVALID);
    if (!count)
        return token_leave(CKR_ARGUMENTS_BAD);
    const CK_ULONG size = *count;
    *count = COUNT(mechanisms);
    if (!list)
        return token_leave(CKR_OK);
    if (size < *count)
        return token_leave(CKR_BUFFER_TOO_SMALL);
    memcpy(list, mechanisms, sizeof mechanisms);
    return token_leave(CKR_OK);
}

CK_RV C_GetMechanismInfo(CK_SLOT_ID slot, CK_MECHANISM_TYPE type, CK_MECHANISM_INFO_PTR info)
{
    const CK_RV rv = token_enter();
    if (rv != CKR_OK)
        return rv;
    if (slot != SLOT)
        return token_leave(CKR_SLOT_ID_INVALID);
    if (type != CKM_RSA_PKCS && type != CKM_RSA_PKCS_PSS)
        return token_leave(CKR_MECHANISM_INVALID);
    if (!info)
        return token_leave(CKR_ARGUMENTS_BAD);
    *info = (CK_MECHANISM_INFO){ RSA_MIN_SIZE * 8, RSA_MAX_SIZE * 8, CKF_SIGN };
    return token_leave(CKR_OK);
}

/* Sessions */

CK_RV C_OpenSession(CK_SLOT_ID slot, CK_FLAGS flags, CK_VOID_PTR application, CK_NOTIFY notify,
                    CK_SESSION_HANDLE_PTR handle)
{
    CK_RV rv = token_enter();
    if (rv != CKR_OK)
        return rv;
    if (slot != SLOT)
        return token_leave(CKR_SLOT_ID_INVALID);
    if (!handle)
        return token_leave(CKR_ARGUMENTS_BAD);
    if (!(flags & CKF_SERIAL_SESSION))
        return token_leave(CKR_SESSION_PARALLEL_NOT_SUPPORTED);
    rv = token_refresh();
    if (rv != CKR_OK)
        return token_leave(rv);
    if (!token.present)
        return token_leave(CKR_TOKEN_NOT_PRESENT);
    /* There is nothing to write to, but programs open such sessions out of habit. */
    const struct session *session = token_open_session(flags & CKF_RW_SESSION);
    if (!session)
        return token_leave(CKR_HOST_MEMORY);
    *handle = session->handle;
    return token_leave(CKR_OK);
}

CK_RV C_CloseSession(CK_SESSION_HANDLE handle)
{
    const CK_RV rv = token_enter();
    return rv == CKR_OK ? token_leave(token_close_session(handle)) : rv;
}

CK_RV C_CloseAllSessions(CK_SLOT_ID slot)
{
    const CK_RV rv = token_enter();
    if (rv != CKR_OK)
        return rv;
    if (slot != SLOT)
        return token_leave(CKR_SLOT_ID_INVALID);
    token_close_all_sessions();
    return token_leave(CKR_OK);
}

CK_RV C_GetSessionInfo(CK_SESSION_HANDLE handle, CK_SESSION_INFO_PTR info)
{
    struct session *session;
    const CK_RV rv = enter_session(handle, &session);
    if (rv != CKR_OK)
        return rv;
    if (!info)
        return token_leave(CKR_ARGUMENTS_BAD);
    *info = (CK_SESSION_INFO){ .slotID = SLOT, .flags = CKF_SERIAL_SESSION };
    if (session->writable) {
        info->flags |= CKF_RW_SESSION;
        info->state = token.logged_in ? CKS_RW_USER_FUNCTIONS : CKS_RW_PUBLIC_SESSION;
    } else {
        info->state = token.logged_in ? CKS_RO_USER_FUNCTIONS : CKS_RO_PUBLIC_SESSION;
    }
    return token_leave(CKR_OK);
}

/* Nobody has to log in, but some programs insist. The PIN is not looked at: the
 * app asks for a code when a signature is made. */
CK_RV C_Login(CK_SESSION_HANDLE handle, CK_USER_TYPE user, CK_UTF8CHAR_PTR pin, CK_ULONG pin_size)
{
    struct session *session;
    const CK_RV rv = enter_session(handle, &session);
    if (rv != CKR_OK)
        return rv;
    if (user != CKU_USER)
        return token_leave(CKR_USER_TYPE_INVALID);
    if (token.logged_in)
        return token_leave(CKR_USER_ALREADY_LOGGED_IN);
    token.logged_in = true;
    return token_leave(CKR_OK);
}

CK_RV C_Logout(CK_SESSION_HANDLE handle)
{
    struct session *session;
    const CK_RV rv = enter_session(handle, &session);
    if (rv != CKR_OK)
        return rv;
    if (!token.logged_in)
        return token_leave(CKR_USER_NOT_LOGGED_IN);
    token.logged_in = false;
    return token_leave(CKR_OK);
}

/* Objects */

CK_RV C_GetAttributeValue(CK_SESSION_HANDLE handle, CK_OBJECT_HANDLE object_handle, CK_ATTRIBUTE_PTR attributes,
                          CK_ULONG count)
{
    struct session *session;
    CK_RV rv = enter_session(handle, &session);
    if (rv != CKR_OK)
        return rv;
    const struct object *object = token_find_object(object_handle);
    if (!object)
        return token_leave(CKR_OBJECT_HANDLE_INVALID);
    if (!attributes && count > 0)
        return token_leave(CKR_ARGUMENTS_BAD);
    /* One attribute that cannot be read does not keep the others from being read. */
    for (CK_ULONG i = 0; i < count; i++) {
        const CK_RV result = object_read(object, &attributes[i]);
        if (rv == CKR_OK)
            rv = result;
    }
    return token_leave(rv);
}

CK_RV C_FindObjectsInit(CK_SESSION_HANDLE handle, CK_ATTRIBUTE_PTR pattern, CK_ULONG count)
{
    struct session *session;
    CK_RV rv = enter_session(handle, &session);
    if (rv != CKR_OK)
        return rv;
    if (session->operation != IDLE)
        return token_leave(CKR_OPERATION_ACTIVE);
    if (!pattern && count > 0)
        return token_leave(CKR_ARGUMENTS_BAD);
    for (CK_ULONG i = 0; i < count; i++) {
        if (!pattern[i].pValue && pattern[i].ulValueLen > 0)
            return token_leave(CKR_ATTRIBUTE_VALUE_INVALID);
    }
    rv = token_load_objects(handle);
    if (rv != CKR_OK)
        return token_leave(rv);
    session = token_find_session(handle);
    session->found_count = session->returned_count = 0;
    for (CK_ULONG i = 0; i < token.objects->count; i++) {
        if (object_matches(&token.objects->list[i], pattern, count))
            session->found[session->found_count++] = token.first_object + i;
    }
    session->operation = SEARCHING;
    return token_leave(CKR_OK);
}

CK_RV C_FindObjects(CK_SESSION_HANDLE handle, CK_OBJECT_HANDLE_PTR objects, CK_ULONG size, CK_ULONG_PTR count)
{
    struct session *session;
    const CK_RV rv = enter_session(handle, &session);
    if (rv != CKR_OK)
        return rv;
    if (session->operation != SEARCHING)
        return token_leave(CKR_OPERATION_NOT_INITIALIZED);
    if (!count || (!objects && size > 0))
        return token_leave(CKR_ARGUMENTS_BAD);
    for (*count = 0; *count < size && session->returned_count < session->found_count; ++*count)
        objects[*count] = session->found[session->returned_count++];
    return token_leave(CKR_OK);
}

CK_RV C_FindObjectsFinal(CK_SESSION_HANDLE handle)
{
    struct session *session;
    const CK_RV rv = enter_session(handle, &session);
    if (rv != CKR_OK)
        return rv;
    if (session->operation != SEARCHING)
        return token_leave(CKR_OPERATION_NOT_INITIALIZED);
    session->operation = IDLE;
    return token_leave(CKR_OK);
}

/* Signing */

static const struct hash {
    CK_MECHANISM_TYPE mechanism;
    CK_RSA_PKCS_MGF_TYPE mgf;
    enum vtk_hash id;
    CK_ULONG size;
} hashes[] = {
    { CKM_SHA_1, CKG_MGF1_SHA1, VTK_HASH_SHA1, 20 },
    { CKM_SHA256, CKG_MGF1_SHA256, VTK_HASH_SHA256, 32 },
    { CKM_SHA384, CKG_MGF1_SHA384, VTK_HASH_SHA384, 48 },
    { CKM_SHA512, CKG_MGF1_SHA512, VTK_HASH_SHA512, 64 },
};

static CK_RV set_pss_parameters(const CK_MECHANISM *mechanism, CK_ULONG modulus_bits, struct signing *signing)
{
    CK_RSA_PKCS_PSS_PARAMS parameters;
    const struct hash *hash = NULL, *mgf_hash = NULL;
    if (!mechanism->pParameter || mechanism->ulParameterLen != sizeof parameters)
        return CKR_MECHANISM_PARAM_INVALID;
    memcpy(&parameters, mechanism->pParameter, sizeof parameters);
    for (size_t i = 0; i < COUNT(hashes); i++) {
        if (hashes[i].mechanism == parameters.hashAlg)
            hash = &hashes[i];
        if (hashes[i].mgf == parameters.mgf)
            mgf_hash = &hashes[i];
    }
    /* RFC 8017, 9.1.1: the encoded message is one bit shorter than the modulus
     * and has two bytes besides the hash and the salt. */
    const CK_ULONG encoded_size = (modulus_bits - 1 + 7) / 8;
    if (!hash || !mgf_hash || parameters.sLen > encoded_size - hash->size - 2)
        return CKR_MECHANISM_PARAM_INVALID;
    signing->hash = hash->id;
    signing->mgf_hash = mgf_hash->id;
    signing->salt_size = parameters.sLen;
    signing->min_data_size = signing->max_data_size = hash->size;
    return CKR_OK;
}

CK_RV C_SignInit(CK_SESSION_HANDLE handle, CK_MECHANISM_PTR mechanism, CK_OBJECT_HANDLE key)
{
    struct session *session;
    CK_RV rv = enter_session(handle, &session);
    if (rv != CKR_OK)
        return rv;
    if (session->operation != IDLE)
        return token_leave(CKR_OPERATION_ACTIVE);
    if (!mechanism)
        return token_leave(CKR_ARGUMENTS_BAD);
    const struct object *object = token_find_object(key);
    if (!object || object->class != CKO_PRIVATE_KEY)
        return token_leave(CKR_KEY_HANDLE_INVALID);
    const struct certificate *certificate = object->certificate;
    struct signing signing = { .signature_size = certificate->modulus.size };
    memcpy(signing.key_id, certificate->id.data, sizeof signing.key_id);
    switch (mechanism->mechanism) {
    case CKM_RSA_PKCS:
        signing.mechanism = VTK_MECH_RSA_PKCS;
        signing.max_data_size = signing.signature_size - 11; /* the least padding there is */
        if (mechanism->pParameter || mechanism->ulParameterLen > 0)
            rv = CKR_MECHANISM_PARAM_INVALID;
        break;
    case CKM_RSA_PKCS_PSS:
        signing.mechanism = VTK_MECH_RSA_PSS;
        rv = set_pss_parameters(mechanism, certificate->modulus_bits, &signing);
        break;
    default:
        rv = CKR_MECHANISM_INVALID;
    }
    if (rv != CKR_OK)
        return token_leave(rv);
    session->signing = signing;
    session->operation = SIGNING;
    return token_leave(CKR_OK);
}

/* Asks the app for a signature, which it does once the user has agreed. */
static CK_RV sign(CK_SESSION_HANDLE session, const struct signing *signing, const CK_BYTE *data, CK_ULONG data_size,
                  CK_BYTE *signature)
{
    struct request request;
    struct answer answer;
    request_begin(&request, VTK_SIGN);
    request_blob(&request, signing->key_id, sizeof signing->key_id);
    request_u32(&request, signing->mechanism);
    request_u32(&request, signing->hash);
    request_u32(&request, signing->mgf_hash);
    request_u32(&request, (uint32_t)signing->salt_size);
    request_blob(&request, data, data_size);
    request_blob(&request, token.document, strlen(token.document));
    const CK_RV rv = token_ask(&request, session, &answer);
    if (rv != CKR_OK)
        return rv;
    struct reader reader = { .rest = { answer.payload, answer.size } };
    const struct blob result = answer_blob(&reader);
    const bool valid = answer_end(&reader) && result.size == signing->signature_size;
    if (valid)
        memcpy(signature, result.data, result.size);
    free(answer.payload);
    return valid ? CKR_OK : CKR_DEVICE_ERROR;
}

CK_RV C_Sign(CK_SESSION_HANDLE handle, CK_BYTE_PTR data, CK_ULONG data_size, CK_BYTE_PTR signature,
             CK_ULONG_PTR signature_size)
{
    struct session *session;
    const CK_RV rv = enter_session(handle, &session);
    if (rv != CKR_OK)
        return rv;
    if (session->operation == WAITING_FOR_APP)
        return token_leave(CKR_OPERATION_ACTIVE);
    if (session->operation != SIGNING)
        return token_leave(CKR_OPERATION_NOT_INITIALIZED);
    /* A copy, because the session may be gone when the app has answered. */
    const struct signing signing = session->signing;

    if (signature_size) {
        const CK_ULONG size = *signature_size;
        *signature_size = signing.signature_size;
        /* Only these two leave the operation as it is. */
        if (!signature)
            return token_leave(CKR_OK);
        if (size < signing.signature_size)
            return token_leave(CKR_BUFFER_TOO_SMALL);
    }
    session->operation = IDLE;
    if (!signature_size || (!data && data_size > 0))
        return token_leave(CKR_ARGUMENTS_BAD);
    if (data_size < signing.min_data_size || data_size > signing.max_data_size)
        return token_leave(CKR_DATA_LEN_RANGE);
    return token_leave(sign(handle, &signing, data, data_size, signature));
}

EXPORT void vtoken_set_document(const char *utf8)
{
    if (token_enter() != CKR_OK)
        return;
    const char *name = utf8 ? utf8 : "";
    size_t size = strnlen(name, sizeof token.document);
    if (size > DOCUMENT_MAX) {
        size = DOCUMENT_MAX;
        while (size > 0 && (name[size] & 0xC0) == 0x80) /* in the middle of a character */
            size--;
    }
    memcpy(token.document, name, size);
    token.document[size] = '\0';
    token_leave(CKR_OK);
}

EXPORT void vtoken_cancel_pending(void)
{
    if (token_enter() != CKR_OK)
        return;
    token_cancel_signatures();
    token_leave(CKR_OK);
}

/* What this token cannot do: one function for each kind of argument list. */

static CK_RV refuse(CK_RV answer)
{
    const CK_RV rv = token_enter();
    return rv == CKR_OK ? token_leave(answer) : rv;
}

#define UNSUPPORTED(name, ...) \
    static CK_RV name(__VA_ARGS__) \
    { \
        return refuse(CKR_FUNCTION_NOT_SUPPORTED); \
    }
UNSUPPORTED(no_slot_event, CK_FLAGS flags, CK_SLOT_ID_PTR slot, CK_VOID_PTR reserved)
UNSUPPORTED(no_init_token, CK_SLOT_ID slot, CK_UTF8CHAR_PTR pin, CK_ULONG pin_size, CK_UTF8CHAR_PTR label)
UNSUPPORTED(no_set_pin, CK_SESSION_HANDLE session, CK_UTF8CHAR_PTR old_pin, CK_ULONG old_size,
            CK_UTF8CHAR_PTR new_pin, CK_ULONG new_size)
UNSUPPORTED(no_set_state, CK_SESSION_HANDLE session, CK_BYTE_PTR state, CK_ULONG size, CK_OBJECT_HANDLE key,
            CK_OBJECT_HANDLE authentication_key)
UNSUPPORTED(no_object, CK_SESSION_HANDLE session, CK_OBJECT_HANDLE object)
UNSUPPORTED(no_object_size, CK_SESSION_HANDLE session, CK_OBJECT_HANDLE object, CK_ULONG_PTR size)
UNSUPPORTED(no_create_object, CK_SESSION_HANDLE session, CK_ATTRIBUTE_PTR attributes, CK_ULONG count,
            CK_OBJECT_HANDLE_PTR object)
UNSUPPORTED(no_copy_object, CK_SESSION_HANDLE session, CK_OBJECT_HANDLE object, CK_ATTRIBUTE_PTR attributes,
            CK_ULONG count, CK_OBJECT_HANDLE_PTR copy)
UNSUPPORTED(no_set_attributes, CK_SESSION_HANDLE session, CK_OBJECT_HANDLE object, CK_ATTRIBUTE_PTR attributes,
            CK_ULONG count)
UNSUPPORTED(no_mechanism, CK_SESSION_HANDLE session, CK_MECHANISM_PTR mechanism)
UNSUPPORTED(no_mechanism_with_key, CK_SESSION_HANDLE session, CK_MECHANISM_PTR mechanism, CK_OBJECT_HANDLE key)
UNSUPPORTED(no_input, CK_SESSION_HANDLE session, CK_BYTE_PTR in, CK_ULONG in_size)
UNSUPPORTED(no_output, CK_SESSION_HANDLE session, CK_BYTE_PTR out, CK_ULONG_PTR out_size)
UNSUPPORTED(no_input_to_output, CK_SESSION_HANDLE session, CK_BYTE_PTR in, CK_ULONG in_size, CK_BYTE_PTR out,
            CK_ULONG_PTR out_size)
UNSUPPORTED(no_verify, CK_SESSION_HANDLE session, CK_BYTE_PTR data, CK_ULONG data_size, CK_BYTE_PTR signature,
            CK_ULONG signature_size)
UNSUPPORTED(no_generate_key, CK_SESSION_HANDLE session, CK_MECHANISM_PTR mechanism, CK_ATTRIBUTE_PTR attributes,
            CK_ULONG count, CK_OBJECT_HANDLE_PTR key)
UNSUPPORTED(no_generate_key_pair, CK_SESSION_HANDLE session, CK_MECHANISM_PTR mechanism,
            CK_ATTRIBUTE_PTR public_attributes, CK_ULONG public_count, CK_ATTRIBUTE_PTR private_attributes,
            CK_ULONG private_count, CK_OBJECT_HANDLE_PTR public_key, CK_OBJECT_HANDLE_PTR private_key)
UNSUPPORTED(no_wrap_key, CK_SESSION_HANDLE session, CK_MECHANISM_PTR mechanism, CK_OBJECT_HANDLE wrapping_key,
            CK_OBJECT_HANDLE key, CK_BYTE_PTR wrapped, CK_ULONG_PTR wrapped_size)
UNSUPPORTED(no_unwrap_key, CK_SESSION_HANDLE session, CK_MECHANISM_PTR mechanism, CK_OBJECT_HANDLE unwrapping_key,
            CK_BYTE_PTR wrapped, CK_ULONG wrapped_size, CK_ATTRIBUTE_PTR attributes, CK_ULONG count,
            CK_OBJECT_HANDLE_PTR key)
UNSUPPORTED(no_derive_key, CK_SESSION_HANDLE session, CK_MECHANISM_PTR mechanism, CK_OBJECT_HANDLE base_key,
            CK_ATTRIBUTE_PTR attributes, CK_ULONG count, CK_OBJECT_HANDLE_PTR key)

/* Left over from PKCS#11 1.0, with this answer prescribed. */
static CK_RV no_parallel_function(CK_SESSION_HANDLE session)
{
    return refuse(CKR_FUNCTION_NOT_PARALLEL);
}

static CK_FUNCTION_LIST functions = {
    .version = { 2, 40 },
    .C_Initialize = C_Initialize,
    .C_Finalize = C_Finalize,
    .C_GetInfo = C_GetInfo,
    .C_GetFunctionList = C_GetFunctionList,
    .C_GetSlotList = C_GetSlotList,
    .C_GetSlotInfo = C_GetSlotInfo,
    .C_GetTokenInfo = C_GetTokenInfo,
    .C_GetMechanismList = C_GetMechanismList,
    .C_GetMechanismInfo = C_GetMechanismInfo,
    .C_InitToken = no_init_token,
    .C_InitPIN = no_input,
    .C_SetPIN = no_set_pin,
    .C_OpenSession = C_OpenSession,
    .C_CloseSession = C_CloseSession,
    .C_CloseAllSessions = C_CloseAllSessions,
    .C_GetSessionInfo = C_GetSessionInfo,
    .C_GetOperationState = no_output,
    .C_SetOperationState = no_set_state,
    .C_Login = C_Login,
    .C_Logout = C_Logout,
    .C_CreateObject = no_create_object,
    .C_CopyObject = no_copy_object,
    .C_DestroyObject = no_object,
    .C_GetObjectSize = no_object_size,
    .C_GetAttributeValue = C_GetAttributeValue,
    .C_SetAttributeValue = no_set_attributes,
    .C_FindObjectsInit = C_FindObjectsInit,
    .C_FindObjects = C_FindObjects,
    .C_FindObjectsFinal = C_FindObjectsFinal,
    .C_EncryptInit = no_mechanism_with_key,
    .C_Encrypt = no_input_to_output,
    .C_EncryptUpdate = no_input_to_output,
    .C_EncryptFinal = no_output,
    .C_DecryptInit = no_mechanism_with_key,
    .C_Decrypt = no_input_to_output,
    .C_DecryptUpdate = no_input_to_output,
    .C_DecryptFinal = no_output,
    .C_DigestInit = no_mechanism,
    .C_Digest = no_input_to_output,
    .C_DigestUpdate = no_input,
    .C_DigestKey = no_object,
    .C_DigestFinal = no_output,
    .C_SignInit = C_SignInit,
    .C_Sign = C_Sign,
    .C_SignUpdate = no_input,
    .C_SignFinal = no_output,
    .C_SignRecoverInit = no_mechanism_with_key,
    .C_SignRecover = no_input_to_output,
    .C_VerifyInit = no_mechanism_with_key,
    .C_Verify = no_verify,
    .C_VerifyUpdate = no_input,
    .C_VerifyFinal = no_input,
    .C_VerifyRecoverInit = no_mechanism_with_key,
    .C_VerifyRecover = no_input_to_output,
    .C_DigestEncryptUpdate = no_input_to_output,
    .C_DecryptDigestUpdate = no_input_to_output,
    .C_SignEncryptUpdate = no_input_to_output,
    .C_DecryptVerifyUpdate = no_input_to_output,
    .C_GenerateKey = no_generate_key,
    .C_GenerateKeyPair = no_generate_key_pair,
    .C_WrapKey = no_wrap_key,
    .C_UnwrapKey = no_unwrap_key,
    .C_DeriveKey = no_derive_key,
    .C_SeedRandom = no_input,
    .C_GenerateRandom = no_input,
    .C_GetFunctionStatus = no_parallel_function,
    .C_CancelFunction = no_parallel_function,
    .C_WaitForSlotEvent = no_slot_event,
};

EXPORT CK_RV C_GetFunctionList(CK_FUNCTION_LIST_PTR_PTR list)
{
    if (!list)
        return CKR_ARGUMENTS_BAD;
    *list = &functions;
    return CKR_OK;
}
