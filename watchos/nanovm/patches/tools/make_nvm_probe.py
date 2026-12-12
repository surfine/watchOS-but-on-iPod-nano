#!/usr/bin/env python3
"""Apply the NanoVM memory probe v2 (patch 0005, supersedes 0002) to a COPY of a 2.1-kernel tree.

    python3 -I make_nvm_probe.py <copy>/xnu

Refuses to touch nano7-watchos/build or nano7-watchos/src. Files come from NanoVM/src/probe.
"""
import os, sys
here = os.path.dirname(os.path.abspath(__file__))
probe = os.path.join(here, "..", "..", "src", "probe")
x = os.path.abspath(sys.argv[1])
if "nano7-watchos" in x:
    sys.exit("refusing to patch a live nano7-watchos tree; pass a copy")

def edit(rel, old, new, count=1):
    p = os.path.join(x, rel); s = open(p).read()
    if s.count(old) != count:
        sys.exit(f"{rel}: anchor found {s.count(old)}x, want {count}")
    open(p, "w").write(s.replace(old, new))

def copy(src, rel):
    open(os.path.join(x, rel), "w").write(open(os.path.join(probe, src)).read())

copy("nvm_probe_vm.c", "osfmk/vm/nvm_probe_vm.c")
copy("nvm_probe_bsd.c", "bsd/kern/nvm_probe_bsd.c")
p = os.path.join(x, "osfmk/arm/pmap.c")
open(p, "a").write(open(os.path.join(probe, "pmap_mappers.c.inc")).read())
edit("osfmk/conf/files.arm", "osfmk/vm/n31_zpager.c                  standard\n",
     "osfmk/vm/n31_zpager.c                  standard\nosfmk/vm/nvm_probe_vm.c                standard\n")
edit("bsd/conf/files", "bsd/kern/n31_usbmux.c                 standard\n",
     "bsd/kern/n31_usbmux.c                 standard\nbsd/kern/nvm_probe_bsd.c              standard\n")
edit("bsd/kern/bsd_init.c", "\tload_init_program(p);\n\tlock_trace = 1;\n",
     "\t{ extern void nvmp_start(void); nvmp_start(); }\t/* NanoVM probe, off unless nvmp=<s> */\n\tload_init_program(p);\n\tlock_trace = 1;\n")
# v2 hooks (NB-03 item 2): clean file page reclaimed / file page read in
edit("osfmk/vm/vm_pageout.c", """			assert(!m->cleaning);
			assert(!m->laundry);

			m->busy = TRUE;
""", """			assert(!m->cleaning);
			assert(!m->laundry);
			if (!object->internal && !m->absent) {	/* NanoVM probe v2 */
				extern void nvm_ws_evict(const void *, uint64_t);
				nvm_ws_evict(object, m->offset);
			}

			m->busy = TRUE;
""")
edit("osfmk/vm/vm_fault.c", """			/*
			 * Call the memory manager to retrieve the data.
			 */
			rc = memory_object_data_request(
				pager,
				offset + object->paging_offset,
				PAGE_SIZE,
				access_required | wants_copy_flag,
				(memory_object_fault_info_t)fault_info);
""", """			/*
			 * Call the memory manager to retrieve the data.
			 */
			uint64_t nvm_t0 = mach_absolute_time();	/* NanoVM probe v2 */
			rc = memory_object_data_request(
				pager,
				offset + object->paging_offset,
				PAGE_SIZE,
				access_required | wants_copy_flag,
				(memory_object_fault_info_t)fault_info);
			if (!object->internal) {
				extern void nvm_ws_fault(const void *, uint64_t, uint64_t);
				nvm_ws_fault(object, offset, nvm_t0);
			}
""")
# NB-03 item 2 change: second chance for refaulted clean file pages (off unless nvm_wsback=1)
edit("osfmk/vm/vm_pageout.c", """#endif /* !CONFIG_EMBEDDED */

			goto reclaim_page;""", """#endif /* !CONFIG_EMBEDDED */
			if (!object->internal && page_prev_state != PAGE_STATE_SPECULATIVE) {	/* NanoVM nvm_wsback */
				extern int nvm_ws_rescue(const void *, uint64_t);
				if (nvm_ws_rescue(object, m->offset))
					goto reactivate_page;
			}

			goto reclaim_page;""")
# NB-03 item 3: count shared-region nesting and log unnesting
edit("osfmk/vm/vm_map.c", """	entry->use_pmap = FALSE;
	if (entry->alias == VM_MEMORY_SHARED_PMAP) {""", """	entry->use_pmap = FALSE;
	{ extern void nvm_unnest_note(void *, uint64_t, uint64_t);	/* NanoVM probe */
	  nvm_unnest_note(map->pmap, entry->vme_start, entry->vme_end); }
	if (entry->alias == VM_MEMORY_SHARED_PMAP) {""")
edit("osfmk/vm/vm_map.c", """						/* we're now nested ! */
""", """						/* we're now nested ! */
						{ extern void nvm_nest_note(void *); nvm_nest_note(map->pmap); }	/* NanoVM probe */
""")
edit("osfmk/vm/vm_map.c", """			if(result)
				panic("vm_map_fork_share: pmap_nest failed!");
""", """			if(result)
				panic("vm_map_fork_share: pmap_nest failed!");
			{ extern void nvm_nest_note(void *); nvm_nest_note(new_map->pmap); }	/* NanoVM probe */
""")
print("probe v2 applied to", x)
