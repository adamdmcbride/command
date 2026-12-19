kernel void ac(const global int4 *src, global int4 *dst, local int4 *loc, int per_wg) {
  event_t e = async_work_group_copy(loc, src + get_group_id(0) * per_wg, per_wg, 0);
  wait_group_events(1, &e);
  e = async_work_group_copy(dst + get_group_id(0) * per_wg, loc, per_wg, 0);
  wait_group_events(1, &e);
}
