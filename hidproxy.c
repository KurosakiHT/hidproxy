/* hid.dll proxy for Wine: forwards everything to hid_wine.dll (a copy of Wine's hid.dll),
 * but makes HidP_SetUsageValue/SetUsages/UnsetUsages fill the report ID into report[0]
 * when it is 0, like Windows does. Wine leaves it 0, so WriteFile fails with
 * ERROR_INVALID_PARAMETER and apps such as spice2x never reach the device. */
typedef long NTSTATUS;
typedef unsigned short USAGE, USHORT;
typedef unsigned long ULONG;
typedef unsigned char UCHAR;
typedef int BOOLEAN_;
typedef void *HMODULE;
typedef void *PPD; /* PHIDP_PREPARSED_DATA */

#define HIDP_STATUS_SUCCESS 0x00110000L

/* HIDP_BUTTON_CAPS / HIDP_VALUE_CAPS both start with UsagePage (USHORT) then ReportID (UCHAR) */
typedef struct { USHORT UsagePage; UCHAR ReportID; UCHAR rest[69]; } CAPS72;

__declspec(dllimport) HMODULE __stdcall LoadLibraryA(const char *);
__declspec(dllimport) void *__stdcall GetProcAddress(HMODULE, const char *);

typedef NTSTATUS (__stdcall *set_value_fn)(int, USAGE, USHORT, USAGE, ULONG, PPD, char *, ULONG);
typedef NTSTATUS (__stdcall *set_usages_fn)(int, USAGE, USHORT, USAGE *, ULONG *, PPD, char *, ULONG);
typedef NTSTATUS (__stdcall *get_caps_fn)(int, USAGE, USHORT, USAGE, CAPS72 *, USHORT *, PPD);

static HMODULE real;
static void *fn(const char *name)
{
    if (!real) real = LoadLibraryA("hid_wine.dll");
    return real ? GetProcAddress(real, name) : 0;
}

static void fill_report_id(const char *caps_fn, int type, USAGE page, USHORT coll, USAGE usage, PPD pp, char *buf, ULONG len)
{
    CAPS72 caps[16];
    USHORT n = 16;
    get_caps_fn get = (get_caps_fn)fn(caps_fn);
    if (!len || buf[0] || !get) return;
    if (get(type, page, coll, usage, caps, &n, pp) == HIDP_STATUS_SUCCESS && n) buf[0] = (char)caps[0].ReportID;
}

NTSTATUS __stdcall proxy_SetUsageValue(int type, USAGE page, USHORT coll, USAGE usage, ULONG value, PPD pp, char *buf, ULONG len)
{
    set_value_fn f = (set_value_fn)fn("HidP_SetUsageValue");
    NTSTATUS st = f(type, page, coll, usage, value, pp, buf, len);
    if (st == HIDP_STATUS_SUCCESS) fill_report_id("HidP_GetSpecificValueCaps", type, page, coll, usage, pp, buf, len);
    return st;
}

static NTSTATUS set_usages(const char *name, int type, USAGE page, USHORT coll, USAGE *list, ULONG *count, PPD pp, char *buf, ULONG len)
{
    set_usages_fn f = (set_usages_fn)fn(name);
    ULONG requested = *count;
    NTSTATUS st = f(type, page, coll, list, count, pp, buf, len);
    if (st == HIDP_STATUS_SUCCESS && requested) fill_report_id("HidP_GetSpecificButtonCaps", type, page, coll, list[0], pp, buf, len);
    return st;
}

NTSTATUS __stdcall proxy_SetUsages(int type, USAGE page, USHORT coll, USAGE *list, ULONG *count, PPD pp, char *buf, ULONG len)
{
    return set_usages("HidP_SetUsages", type, page, coll, list, count, pp, buf, len);
}

NTSTATUS __stdcall proxy_UnsetUsages(int type, USAGE page, USHORT coll, USAGE *list, ULONG *count, PPD pp, char *buf, ULONG len)
{
    return set_usages("HidP_UnsetUsages", type, page, coll, list, count, pp, buf, len);
}
