#ifndef KCD_IMPORT_H
#define KCD_IMPORT_H
/* The entry of a loaded 64-bit image's import table through which it calls dll!name, or NULL. The entry holds the function's address; change it with
 * kcd_table_write(). Imports by number are skipped. No other function is called, so it is safe while the loader is at work. */
static int kcd_import_eq(const char *a, const char *b, int fold)   /* fold: big and small letters are the same */
{
    for (;; a++, b++) { char x = *a, y = *b; if (fold) { if (x >= 'A' && x <= 'Z') x += 32; if (y >= 'A' && y <= 'Z') y += 32; } if (x != y) return 0; if (!x) return 1; }
}
static void **kcd_import(BYTE *base, const char *dll, const char *name)
{
    IMAGE_NT_HEADERS64 *nt = (IMAGE_NT_HEADERS64 *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew); DWORD at = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    IMAGE_IMPORT_DESCRIPTOR *im = (IMAGE_IMPORT_DESCRIPTOR *)(base + at);
    if (!at) return NULL;
    for (; im->Name; im++) { IMAGE_THUNK_DATA64 *o, *t; if (!im->OriginalFirstThunk || !kcd_import_eq((char *)base + im->Name, dll, 1)) continue;
        o = (IMAGE_THUNK_DATA64 *)(base + im->OriginalFirstThunk); t = (IMAGE_THUNK_DATA64 *)(base + im->FirstThunk);
        for (; o->u1.AddressOfData; o++, t++) if (!(o->u1.Ordinal & IMAGE_ORDINAL_FLAG64) && kcd_import_eq((char *)((IMAGE_IMPORT_BY_NAME *)(base + o->u1.AddressOfData))->Name, name, 0)) return (void **)&t->u1.Function; }
    return NULL;
}
#endif
