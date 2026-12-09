.note.gnu.build-id :
{
    hs_build_id_note = .;
    KEEP(*(.note.gnu.build-id))
} GROUP_LINK_IN(ROMABLE_REGION)
