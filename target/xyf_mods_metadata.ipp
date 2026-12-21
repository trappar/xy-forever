namespace record = xyf::package_record;
namespace json = xyf_core::json;
struct MetadataWork {
    uint8_t raw[json::document_bytes];
    record::Workspace parse;
    char text[xyf::manifest::max_text];
};
static_assert(sizeof(MetadataWork) <= usb_service::mods_metadata_bytes,
              "the record's work fits in the idle report slot");
