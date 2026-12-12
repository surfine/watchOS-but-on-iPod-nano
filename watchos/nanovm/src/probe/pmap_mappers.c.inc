
#if defined(BOARD_CONFIG_S5L8740_N31)
/* NanoVM probe: distinct pmaps mapping physical page pn (first `max` kept in
 * out[]); returns the distinct count, capped at 64. Read-only, under LOCK_PVH. */
int n31_pmap_page_mappers(ppnum_t pn, pmap_t *out, int max);
int n31_pmap_page_mappers(ppnum_t pn, pmap_t *out, int max)
{
    pv_rooted_entry_t pv_h, pv_e;
    int n = 0, steps = 0;
    if (!pmap_initialized || !pmap_valid_page(pn))
        return 0;
    pv_h = pai_to_pvh(pn);
    LOCK_PVH(pn);
    if (pv_h->pmap != PMAP_NULL) {
        pv_e = pv_h;
        do {
            pmap_t p = pv_e->pmap;
            int k, lim = n < max ? n : max;
            for (k = 0; k < lim; k++)
                if (out[k] == p) break;
            if (k == lim) {
                if (n < max) out[n] = p;
                n++;
            }
            pv_e = (pv_rooted_entry_t) queue_next(&pv_e->qlink);
        } while (pv_e != pv_h && ++steps < 64);
    }
    UNLOCK_PVH(pn);
    return n;
}
#endif
