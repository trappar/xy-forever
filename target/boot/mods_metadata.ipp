namespace json = xyf_core::json;
struct MetadataWork {
    uint8_t raw[json::document_bytes];
    json::Workspace json;
};
static_assert(sizeof(MetadataWork) <= usb_menu::mods_metadata_bytes, "the record's work fits in the idle report slot");
