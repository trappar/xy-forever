#include "work.hpp"
namespace xyf_core { namespace work_detail {
bool call(Work& work) { return work.checkpoint(); }
}}
