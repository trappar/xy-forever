// Included by content_job.hpp inside xyf::content.
template<class Io> static void abandon(Job& j, Io& io) {
    if (j.fd >= 0 && !io.lost()) io.close(j.fd);
    j.fd = -1;
    j.sub = 0;
}
// Whole file into t (at most cap bytes; more is e_size), its SHA-256 in j.digest. One request per call.
template<class Io> static uint32_t load(Job& j, Io& io, const char* path, Text& t, uint32_t cap) {
    if (j.sub == 0) {
        j.fd = io.open(path, false);
        if (j.fd < 0) {
            if (j.fd == -2 && !io.lost()) return x_missing;
            fail_request(j, io, e_open, path);
            j.fd = -1;
            return x_failed;
        }
        j.sha.reset();
        t.length = 0;
        j.sub = 1;
        return x_more;
    }
    if (j.sub == 1) {
        const uint32_t room = cap - t.length;
        const int got = io.read_hash(j.fd, j.sha, t.data + t.length, room);
        if (got < 0 || uint32_t(got) > room) {
            const bool lost = io.lost();
            abandon(j, io);
            fail(j, lost ? e_link : got > 0 ? e_size : e_read, 0, path);
            return x_failed;
        }
        if (!got) {
            j.sub = 2;
            return x_more;
        }
        t.length += uint32_t(got);
        return x_more;
    }
    const int c = io.close(j.fd);
    j.fd = -1;
    j.sub = 0;
    if (c) {
        fail_request(j, io, e_read, path);
        return x_failed;
    }
    j.sha.finish(j.digest);
    return x_done;
}
template<class Io> static uint32_t load(Job& j, Io& io, const char* path, Text& t) {
    return load(j, io, path, t, t.capacity);
}
// t in path's place (records/replace.hpp), read back first. The caller checked path with `allowed`.
template<class Io> static uint32_t store(Job& j, Io& io, const char* path, const Text& t) {
    if (!j.sub) j.put.step = 0;
    const int r = records::replace(j.put, io, path, t.data, t.length, j.buffer, sizeof(j.buffer));
    j.fd = j.put.fd;
    j.sub = j.put.step;
    if (r == records::replace_more) return x_more;
    if (r == records::replace_done) return x_done;
    fail(j,
         io.lost()                   ? e_link :
         r == records::failed_write  ? e_write :
         r == records::failed_verify ? e_verify :
                                       e_rename,
         0, path);
    return x_failed;
}
