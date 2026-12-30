/*
 * Windows Phone 8.1 has CreateFileMappingFromApp and MapViewOfFileFromApp, but refuses a section that may run code through
 * the first; the plain functions grant it (app/Wp81Probe). build.sh has the core call these in their place.
 */
#include <windows.h>

WINBASEAPI HANDLE WINAPI CreateFileMappingW(HANDLE, LPSECURITY_ATTRIBUTES, DWORD, DWORD, DWORD, LPCWSTR);
WINBASEAPI LPVOID WINAPI MapViewOfFile(HANDLE, DWORD, DWORD, DWORD, SIZE_T);

HANDLE WINAPI mg_wp81_create_mapping(HANDLE file, PSECURITY_ATTRIBUTES sa, ULONG protect, ULONG64 size, PCWSTR name)
{
    return CreateFileMappingW(file, sa, protect, (DWORD)(size >> 32), (DWORD)size, name);
}

PVOID WINAPI mg_wp81_map_view(HANDLE section, ULONG access, ULONG64 offset, SIZE_T size)
{
    return MapViewOfFile(section, access, (DWORD)(offset >> 32), (DWORD)offset, size);
}
