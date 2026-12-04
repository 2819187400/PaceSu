/* SPDX-License-Identifier: GPL-2.0-only */
/* Adapted from KOWX712/KernelSU avc spoofing (GPL-2.0-only). */
#include <linux/security.h>
#include <linux/atomic.h>
#include <linux/version.h>
#include <linux/string.h>
#include <linux/errno.h>

#include "policy/feature.h"
#include "feature/avc_spoof.h"
#include "klog.h"
#include "runtime/ksud_boot.h"

/*
 * AVC logging receives a target SID.  This feature changes only the SID used
 * for audit rendering; it does not change the AVC decision or SELinux policy.
 */
static u32 su_sid;
static u32 ksu_sid;
static u32 priv_app_sid;
static bool sids_resolved;

/*
 * Upstream default: the feature is ON out of the box, so the boot-completed
 * late init arms the probe on every boot without any manager toggle being
 * flipped (this is why a fresh install already reports "enabled").
 *
 * disable_spoof is the armed/unarmed state of the kprobe, not the user's
 * choice: it starts at 1 because nothing is hooked yet during early boot and
 * only ksu_avc_spoof_enable() clears it after the SIDs resolved and the probe
 * registered. The feature value reported by avc_spoof_feature_get() must be
 * derived from disable_spoof, otherwise the manager reports a state the kernel
 * never applied.
 */
static atomic_t disable_spoof = ATOMIC_INIT(1);
static bool ksu_avc_spoof_enabled = true;
static bool boot_completed;

#ifdef CONFIG_KPROBES
#include <linux/kprobes.h>
#include <linux/slab.h>
#include "arch.h"

static struct kprobe *slow_avc_audit_kp;

static int slow_avc_audit_pre_handler(struct kprobe *p, struct pt_regs *regs)
{
    u32 *tsid;

    if (atomic_read(&disable_spoof))
        return 0;

    /*
     * slow_avc_audit changed ABI across Android/Linux versions:
     *   < 6.4: tsid is the third argument
     * >= 6.4: tsid is the second argument
     *
     * This matches the upstream implementation and keeps the probe from
     * writing to the state/ssid argument on newer kernels.
     */
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 4, 0)
    tsid = (u32 *)&PT_REGS_PARM2(regs);
#else
    tsid = (u32 *)&PT_REGS_PARM3(regs);
#endif

    if (*tsid == su_sid || *tsid == ksu_sid) {
        pr_info_ratelimited("avc_spoof: replace tsid %u with %u\n", *tsid, priv_app_sid);
        *tsid = priv_app_sid;
    }
    return 0;
}

static struct kprobe *init_avc_kprobe(const char *name, kprobe_pre_handler_t handler)
{
    struct kprobe *kp = kzalloc(sizeof(*kp), GFP_KERNEL);
    int ret;

    if (!kp)
        return NULL;

    kp->symbol_name = name;
    kp->pre_handler = handler;
    ret = register_kprobe(kp);
    pr_info("avc_spoof: register_%s kprobe: %d\n", name, ret);
    if (ret) {
        kfree(kp);
        return NULL;
    }
    return kp;
}

static void destroy_avc_kprobe(struct kprobe **kp_ptr)
{
    struct kprobe *kp = *kp_ptr;

    if (!kp)
        return;
    unregister_kprobe(kp);
    synchronize_rcu();
    kfree(kp);
    *kp_ptr = NULL;
}
#endif /* CONFIG_KPROBES */

static int resolve_avc_sid(const char *context, u32 *sid)
{
    int ret = security_secctx_to_secid(context, strlen(context), sid);

    if (!ret)
        pr_info("avc_spoof: %s SID: %u\n", context, *sid);
    return ret;
}

static int get_avc_sids(void)
{
    /*
     * priv_app carries per-device categories: AOSP uses c512,c768, but several
     * vendor policies only define the base domain or a single category.  Probe
     * them in order so the probe is not left unarmed on those devices.
     */
    static const char *const priv_app_contexts[] = {
        "u:r:priv_app:s0:c512,c768",
        "u:r:priv_app:s0",
        "u:r:priv_app:s0:c768",
        "u:r:priv_app:s0:c512",
    };
    unsigned int i;
    int ret;

    if (sids_resolved)
        return 0;

    if (!su_sid) {
        ret = resolve_avc_sid("u:r:su:s0", &su_sid);
        if (ret) {
            pr_info("avc_spoof: su SID not found\n");
            return ret;
        }

        ret = resolve_avc_sid("u:r:ksu:s0", &ksu_sid);
        if (ret) {
            /* No ksu domain in this policy: keep su covered and move on. */
            ksu_sid = su_sid;
            pr_info("avc_spoof: ksu SID not found, reusing su SID\n");
        }
    }

    for (i = 0; i < sizeof(priv_app_contexts) / sizeof(priv_app_contexts[0]); i++) {
        if (!resolve_avc_sid(priv_app_contexts[i], &priv_app_sid)) {
            sids_resolved = true;
            return 0;
        }
    }

    /* All three SIDs must be known, otherwise the handler would compare
     * against a zero priv_app SID and silently rewrite nothing.
     */
    pr_info("avc_spoof: priv_app SID not found\n");
    return -ENOENT;
}

void ksu_avc_spoof_disable(void)
{
#ifdef CONFIG_KPROBES
    pr_info("avc_spoof: unregister slow_avc_audit kprobe\n");
    destroy_avc_kprobe(&slow_avc_audit_kp);
#endif
    atomic_set(&disable_spoof, 1);
    pr_info("avc_spoof: slow_avc_audit spoofing disabled\n");
}

void ksu_avc_spoof_enable(void)
{
    int ret;

#ifdef CONFIG_KPROBES
    if (!atomic_read(&disable_spoof) && slow_avc_audit_kp)
        return; /* already armed */
#endif

    ret = get_avc_sids();
    if (ret) {
        pr_info("avc_spoof: SID resolution failed: %d\n", ret);
        atomic_set(&disable_spoof, 1);
        return;
    }

#ifdef CONFIG_KPROBES
    if (!slow_avc_audit_kp) {
        pr_info("avc_spoof: register slow_avc_audit kprobe\n");
        slow_avc_audit_kp = init_avc_kprobe("slow_avc_audit", slow_avc_audit_pre_handler);
        if (!slow_avc_audit_kp) {
            atomic_set(&disable_spoof, 1);
            pr_err("avc_spoof: failed to register slow_avc_audit kprobe\n");
            return;
        }
    }
    atomic_set(&disable_spoof, 0);
    pr_info("avc_spoof: slow_avc_audit spoofing enabled\n");
#else
    atomic_set(&disable_spoof, 1);
    pr_err("avc_spoof: CONFIG_KPROBES is disabled\n");
#endif
}

static int avc_spoof_feature_get(u64 *value)
{
#ifdef CONFIG_KPROBES
    /*
     * Report the real state of the probe, not the last requested value: the
     * manager and `ksud feature save` both read this, so reporting a value the
     * kernel never applied is what makes the toggle look enabled yet do nothing.
     */
    *value = (!atomic_read(&disable_spoof) && slow_avc_audit_kp) ? 1 : 0;
#else
    *value = 0;
#endif
    return 0;
}

static int avc_spoof_feature_set(u64 value)
{
    bool enable = value != 0;

    /*
     * Never early-return on "the flag already matches": the probe can be down
     * while the flag says on (previous SID/kprobe failure, or a toggle flipped
     * before boot completed), and returning success there is exactly what makes
     * the manager show an enabled switch that does nothing.
     */
    ksu_avc_spoof_enabled = enable;

    if (!enable) {
        ksu_avc_spoof_disable();
        return 0;
    }

    /* Arm immediately instead of waiting for boot completed: SIDs are usually
     * resolvable as soon as the policy is loaded, and a runtime toggle must take
     * effect now.
     */
    ksu_avc_spoof_enable();
    if (!atomic_read(&disable_spoof))
        return 0;

    if (!boot_completed) {
        /* Keep the intent; ksu_avc_spoof_late_init() retries once boot is done. */
        pr_info("avc_spoof: deferred until boot completed\n");
        return 0;
    }

    /* Do not keep a flag the kernel could not back with a live probe. */
    ksu_avc_spoof_enabled = false;
    return -EIO;
}

static const struct ksu_feature_handler avc_spoof_handler = {
    .feature_id = KSU_FEATURE_AVC_SPOOF,
    .name = "avc_spoof",
    .get_handler = avc_spoof_feature_get,
    .set_handler = avc_spoof_feature_set,
};
static bool avc_spoof_registered;

void ksu_avc_spoof_late_init(void)
{
    boot_completed = true;
    if (!ksu_avc_spoof_enabled)
        return;

    ksu_avc_spoof_enable();
    if (atomic_read(&disable_spoof)) {
        /* Boot is over: either it works now or the manager must show it off. */
        ksu_avc_spoof_enabled = false;
    }
}

void __init ksu_avc_spoof_init(void)
{
#ifndef CONFIG_KPROBES
    pr_warn("avc_spoof: CONFIG_KPROBES is disabled; feature unavailable\n");
    return;
#endif
    avc_spoof_registered = !ksu_register_feature_handler(&avc_spoof_handler);
    if (!avc_spoof_registered) {
        pr_err("avc_spoof: failed to register feature handler\n");
        return;
    }

    /*
     * Try to arm right away so the reported state is already truthful when the
     * manager starts; if the policy is not ready yet this fails harmlessly and
     * ksu_avc_spoof_late_init() retries at boot completed.
     */
    if (ksu_avc_spoof_enabled)
        ksu_avc_spoof_enable();
}

void __exit ksu_avc_spoof_exit(void)
{
    /* Unconditional: the probe may still be armed after a failed set(). */
    ksu_avc_spoof_disable();
    if (avc_spoof_registered)
        ksu_unregister_feature_handler(KSU_FEATURE_AVC_SPOOF);
}
