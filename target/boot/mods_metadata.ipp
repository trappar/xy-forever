namespace json = xyf_core::json;
struct MetadataWork {
    uint8_t raw[json::config_bytes + 1]; // (the parse's NUL)
    json_t pool[json::config_count];
};
static_assert(sizeof(MetadataWork) <= usb_menu::mods_metadata_bytes, "the record's work fits in the idle report slot");
