// SPDX-License-Identifier: GPL-2.0
/*
 * Test for guest_adaptive_pebs, the module parameter of kvm_intel that exposes
 * adaptive PEBS and the load latency threshold MSR to guests.
 *
 * With the parameter off (the default), MSR_PEBS_LD_LAT_THRESHOLD and
 * MSR_PEBS_DATA_CFG do not exist for a guest.  With it on, the guest can use
 * both, but it cannot ask for LBR records, which would hold host branches.
 */
#include <linux/bitmap.h>

#include "kvm_test_harness.h"
#include "kvm_util.h"
#include "processor.h"
#include "vmx.h"

#define CAP_PEBS_FORMAT		GENMASK_ULL(11, 8)
#define CAP_PEBS_BASELINE	BIT_ULL(14)
#define LD_LAT_VALID		GENMASK_ULL(15, 0)
#define DATA_CFG_VALID		GENMASK_ULL(2, 0)	/* memory info, GPRs, XMMs */

static u64 host_cap;

static void check_write(u32 msr, u64 val, bool ok)
{
	u64 old = 0, new = 0;
	u8 vector;

	GUEST_ASSERT_EQ(rdmsr_safe(msr, &old), 0);
	vector = wrmsr_safe(msr, val);
	__GUEST_ASSERT(vector == (ok ? 0 : GP_VECTOR),
		       "WRMSR(0x%x, 0x%lx): expected %s, got %s", msr, val,
		       ok ? "success" : "#GP", ex_str(vector));
	GUEST_ASSERT_EQ(rdmsr_safe(msr, &new), 0);
	GUEST_ASSERT_EQ(new, ok ? val : old);
}

static void guest_exposed(void)
{
	u64 val;
	int i;

	/* What a Linux guest does at boot: read, flip bits 0 and 4, read back. */
	GUEST_ASSERT_EQ(rdmsr(MSR_PEBS_LD_LAT_THRESHOLD), 0);
	check_write(MSR_PEBS_LD_LAT_THRESHOLD, 0x11, true);
	check_write(MSR_PEBS_LD_LAT_THRESHOLD, 0, true);

	for (i = 0; i < 64; i++) {
		val = BIT_ULL(i);
		check_write(MSR_PEBS_LD_LAT_THRESHOLD, val, !(val & ~LD_LAT_VALID));
		check_write(MSR_PEBS_DATA_CFG, val, !(val & ~DATA_CFG_VALID));
	}
	check_write(MSR_PEBS_LD_LAT_THRESHOLD, LD_LAT_VALID, true);
	check_write(MSR_PEBS_LD_LAT_THRESHOLD, LD_LAT_VALID + 1, false);
	check_write(MSR_PEBS_DATA_CFG, DATA_CFG_VALID, true);
	/* All 32 LBR entries, with and without the group's enable bit. */
	check_write(MSR_PEBS_DATA_CFG, 0x1f000008, false);
	check_write(MSR_PEBS_DATA_CFG, 0x1f000000, false);

	/* The two are separate registers. */
	check_write(MSR_PEBS_LD_LAT_THRESHOLD, 128, true);
	check_write(MSR_PEBS_DATA_CFG, 1, true);
	GUEST_ASSERT_EQ(rdmsr(MSR_PEBS_LD_LAT_THRESHOLD), 128);
	GUEST_DONE();
}

static void guest_hidden(void)
{
	u64 val;

	GUEST_ASSERT_EQ(rdmsr_safe(MSR_PEBS_LD_LAT_THRESHOLD, &val), GP_VECTOR);
	GUEST_ASSERT_EQ(wrmsr_safe(MSR_PEBS_LD_LAT_THRESHOLD, 0x11), GP_VECTOR);
	GUEST_ASSERT_EQ(rdmsr_safe(MSR_PEBS_DATA_CFG, &val), GP_VECTOR);
	GUEST_ASSERT_EQ(wrmsr_safe(MSR_PEBS_DATA_CFG, 1), GP_VECTOR);
	GUEST_DONE();
}

static void guest_set_own(u64 val)
{
	wrmsr(MSR_PEBS_LD_LAT_THRESHOLD, val);
	GUEST_SYNC(0);
	GUEST_ASSERT_EQ(rdmsr(MSR_PEBS_LD_LAT_THRESHOLD), val);
	GUEST_DONE();
}

static void run(struct kvm_vcpu *vcpu, u64 expected)
{
	struct ucall uc;

	vcpu_run(vcpu);
	switch (get_ucall(vcpu, &uc)) {
	case UCALL_ABORT:
		REPORT_GUEST_ASSERT(uc);
		break;
	default:
		TEST_ASSERT_EQ(uc.cmd, expected);
	}
}

KVM_ONE_VCPU_TEST_SUITE(vmx_pebs_ld_lat);

/* The capability that KVM reports follows the parameter, in both directions. */
KVM_ONE_VCPU_TEST(vmx_pebs_ld_lat, capability_follows_parameter, guest_hidden)
{
	TEST_ASSERT_EQ(!!(host_cap & CAP_PEBS_BASELINE),
		       get_kvm_intel_param_bool("guest_adaptive_pebs"));
	if (host_cap & CAP_PEBS_BASELINE)
		TEST_ASSERT((host_cap & CAP_PEBS_FORMAT) >> 8 >= 4,
			    "baseline with PEBS format < 4: 0x%lx", host_cap);
}

/* A guest without PEBS never sees the MSRs, whatever the parameter says. */
KVM_ONE_VCPU_TEST(vmx_pebs_ld_lat, no_pebs_no_msrs, guest_hidden)
{
	vcpu_set_msr(vcpu, MSR_IA32_PERF_CAPABILITIES, 0);
	run(vcpu, UCALL_DONE);
}

/* With everything that KVM offers: usable if on, absent if off. */
KVM_ONE_VCPU_TEST(vmx_pebs_ld_lat, full_capabilities, guest_exposed)
{
	vcpu_set_msr(vcpu, MSR_IA32_PERF_CAPABILITIES, host_cap);
	if (!(host_cap & CAP_PEBS_BASELINE))
		vcpu_arch_set_entry_point(vcpu, guest_hidden);
	run(vcpu, UCALL_DONE);
}

/* Each vCPU has its own threshold, and userspace can read and write it. */
KVM_ONE_VCPU_TEST(vmx_pebs_ld_lat, one_threshold_per_vcpu, guest_set_own)
{
	struct kvm_vcpu *other;

	if (!(host_cap & CAP_PEBS_BASELINE)) {
		pr_info("one_threshold_per_vcpu: nothing to test, the parameter is off\n");
		return;
	}

	other = vm_vcpu_add(vcpu->vm, vcpu->id + 1, guest_set_own);
	vcpu_set_msr(vcpu, MSR_IA32_PERF_CAPABILITIES, host_cap);
	vcpu_set_msr(other, MSR_IA32_PERF_CAPABILITIES, host_cap);
	vcpu_args_set(vcpu, 1, 128);
	vcpu_args_set(other, 1, 350);

	run(vcpu, UCALL_SYNC);
	run(other, UCALL_SYNC);
	TEST_ASSERT_EQ(vcpu_get_msr(vcpu, MSR_PEBS_LD_LAT_THRESHOLD), 128);
	TEST_ASSERT_EQ(vcpu_get_msr(other, MSR_PEBS_LD_LAT_THRESHOLD), 350);
	TEST_ASSERT(!_vcpu_set_msr(vcpu, MSR_PEBS_LD_LAT_THRESHOLD, BIT_ULL(16)),
		    "KVM_SET_MSRS accepted a threshold above 16 bits");
	run(vcpu, UCALL_DONE);
	run(other, UCALL_DONE);
}

int main(int argc, char *argv[])
{
	TEST_REQUIRE(kvm_is_pmu_enabled());
	TEST_REQUIRE(kvm_cpu_has(X86_FEATURE_PDCM));
	TEST_REQUIRE(kvm_cpu_has_p(X86_PROPERTY_PMU_VERSION) &&
		     kvm_cpu_property(X86_PROPERTY_PMU_VERSION) > 0);
	TEST_REQUIRE(!access("/sys/module/kvm_intel/parameters/guest_adaptive_pebs", F_OK));

	host_cap = kvm_get_feature_msr(MSR_IA32_PERF_CAPABILITIES);
	TEST_REQUIRE(host_cap & CAP_PEBS_FORMAT);

	return test_harness_run(argc, argv);
}
