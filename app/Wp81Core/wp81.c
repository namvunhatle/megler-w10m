/*
 * Windows Phone 8.1 has CreateFileMappingFromApp and MapViewOfFileFromApp, but refuses a section that may run code through
 * the first; the plain functions grant it (app/Wp81Probe). build.sh has the core call these in their place.
 */
/* (For an app the SDK's headers make the plain functions inline calls of the FromApp ones: here the desktop's are declared.) */
#undef WINAPI_FAMILY
#define WINAPI_FAMILY 100 /* WINAPI_FAMILY_DESKTOP_APP */
#define _ARM_WINAPI_PARTITION_DESKTOP_SDK_AVAILABLE 1
#include <windows.h>

HANDLE WINAPI mg_wp81_create_mapping(HANDLE file, PSECURITY_ATTRIBUTES sa, ULONG protect, ULONG64 size, PCWSTR name)
{
    return CreateFileMappingW(file, sa, protect, (DWORD)(size >> 32), (DWORD)size, name);
}

PVOID WINAPI mg_wp81_map_view(HANDLE section, ULONG access, ULONG64 offset, SIZE_T size)
{
    return MapViewOfFile(section, access, (DWORD)(offset >> 32), (DWORD)offset, size);
}
