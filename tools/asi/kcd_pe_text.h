#ifndef KCD_PE_TEXT_H
#define KCD_PE_TEXT_H
/* Locate the text section in the offline test image. */
static BYTE *text_of(BYTE *base, SIZE_T *size, DWORD *raw)
{
    IMAGE_NT_HEADERS64 *nt = (IMAGE_NT_HEADERS64 *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++, s++)
        if (s->Characteristics & IMAGE_SCN_MEM_EXECUTE) { *size = s->Misc.VirtualSize; *raw = s->PointerToRawData; return base + s->VirtualAddress; }
    return NULL;
}
#endif
