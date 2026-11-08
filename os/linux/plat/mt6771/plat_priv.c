/*
* Copyright (C) 2016 MediaTek Inc.
*
* This program is free software: you can redistribute it and/or modify it under the terms of the
* GNU General Public License version 2 as published by the Free Software Foundation.
*
* This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY;
* without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
* See the GNU General Public License for more details.
*
* You should have received a copy of the GNU General Public License along with this program.
* If not, see <http://www.gnu.org/licenses/>.
*/

#include <linux/version.h>

#if LINUX_VERSION_CODE <= KERNEL_VERSION(4, 4, 146)
#include "legacy_controller.h"
#elif LINUX_VERSION_CODE < KERNEL_VERSION(4, 19, 0)
#include <cpu_ctrl.h>
#endif

#include <linux/pm_qos.h>

#if LINUX_VERSION_CODE >= KERNEL_VERSION(4, 19, 0) && defined(FREQ_QOS_MAX_DEFAULT_VALUE)
#define USE_FREQ_QOS 1
#include <linux/cpufreq.h>
#include <linux/list.h>
#include <linux/slab.h>
#endif

#if IS_ENABLED(CONFIG_MTK_EMI) || IS_ENABLED(CONFIG_MTK_EMI_LEGACY)
#include <mt_emi_api.h>
#endif

#ifdef CONFIG_MTK_QOS_SUPPORT
#include <helio-dvfsrc-opp.h>
#endif

#include "gl_typedef.h"

#define MAX_CPU_FREQ 2340000 /* in kHZ */
#define CLUSTER_NUM  2       /* 2 clusters, 4 big cores + 4 little cores */

#ifdef CONFIG_MTK_QOS_SUPPORT

static DEFINE_MUTEX(grPmQosLock);

#endif

#ifdef USE_FREQ_QOS
static DEFINE_MUTEX(wlan_policy_lock);
static LIST_HEAD(wlan_policy_list);

struct wlan_policy {
	struct freq_qos_request qos_req;
	struct list_head list;
	int cpu;
};

static void kalRemoveCpuFreqRequests(void)
{
	struct wlan_policy *wReq, *prNext;

	list_for_each_entry_safe(wReq, prNext, &wlan_policy_list, list) {
		freq_qos_remove_request(&wReq->qos_req);
		list_del(&wReq->list);
		kfree(wReq);
	}
}

static void kalSetCpuFreq(s32 freq)
{
	int cpu, ret;
	struct cpufreq_policy *policy;
	struct wlan_policy *wReq;
	bool fgFail = false;

	if (list_empty(&wlan_policy_list)) {
		for_each_possible_cpu(cpu) {
			policy = cpufreq_cpu_get(cpu);
			if (!policy)
				continue;

			wReq = kzalloc(sizeof(struct wlan_policy), GFP_KERNEL);
			if (!wReq) {
				fgFail = true;
				goto end;
			}
			wReq->cpu = cpu;

			ret = freq_qos_add_request(&policy->constraints,
				&wReq->qos_req, FREQ_QOS_MIN, FREQ_QOS_MIN_DEFAULT_VALUE);
			if (ret < 0) {
				pr_debug("freq_qos_add_request fail cpu%d ret=%d\n",
					 wReq->cpu, ret);
				kfree(wReq);
				fgFail = true;
				goto end;
			}

			list_add_tail(&wReq->list, &wlan_policy_list);
end:
			cpufreq_cpu_put(policy);
			if (fgFail)
				break;
		}

		if (fgFail)
			kalRemoveCpuFreqRequests();
	}

	list_for_each_entry(wReq, &wlan_policy_list, list) {
		ret = freq_qos_update_request(&wReq->qos_req, freq);
		if (ret < 0)
			pr_debug("freq_qos_update_request fail cpu%d freq=%d ret=%d\n",
				 wReq->cpu, freq, ret);
	}
}
#endif

int kalBoostCpu(unsigned int level)
{
#if LINUX_VERSION_CODE < KERNEL_VERSION(4, 19, 0)
	int i = 0;
	struct ppm_limit_data freq_to_set[CLUSTER_NUM];
#endif
	static unsigned int requested;

#ifdef CONFIG_MTK_QOS_SUPPORT
	static struct pm_qos_request wifi_qos_request;
#endif

#ifdef USE_FREQ_QOS
	mutex_lock(&wlan_policy_lock);
	if (level)
		kalSetCpuFreq(MAX_CPU_FREQ);
	else
		kalRemoveCpuFreqRequests();
	mutex_unlock(&wlan_policy_lock);
#elif LINUX_VERSION_CODE < KERNEL_VERSION(4, 19, 0)
	for (i = 0; i < CLUSTER_NUM; i++) {
		freq_to_set[i].max = -1; /* -1 means don't care */
		freq_to_set[i].min = level ? MAX_CPU_FREQ : -1;
	}
	update_userlimit_cpu_freq(CPU_KIR_WIFI, CLUSTER_NUM, freq_to_set);
#endif

#ifdef CONFIG_MTK_QOS_SUPPORT

	mutex_lock(&grPmQosLock);
	if (level) {
		if (!requested) {
			requested = 1;
			pm_qos_add_request(&wifi_qos_request, PM_QOS_EMI_OPP, DDR_OPP_0);
		}
		pm_qos_update_request(&wifi_qos_request, DDR_OPP_0);
	} else if (requested) {
		pm_qos_update_request(&wifi_qos_request, DDR_OPP_UNREQ);
		pm_qos_remove_request(&wifi_qos_request);
		requested = 0;
	}
	mutex_unlock(&grPmQosLock);

#endif

	return 0;
}

#if IS_ENABLED(CONFIG_MTK_EMI) || IS_ENABLED(CONFIG_MTK_EMI_LEGACY)
VOID kalSetEmiMpuProtection(phys_addr_t emiPhyBase, UINT_32 size, BOOLEAN enable)
{
	struct emi_region_info_t region_info;

	/*set MPU for EMI share Memory */
	region_info.start = emiPhyBase;
	region_info.end = emiPhyBase + size - 1;
	region_info.region = 25;
	SET_ACCESS_PERMISSION(region_info.apc, UNLOCK, FORBIDDEN, FORBIDDEN, FORBIDDEN, FORBIDDEN,
			      FORBIDDEN, FORBIDDEN, FORBIDDEN, FORBIDDEN, FORBIDDEN, FORBIDDEN,
			      FORBIDDEN, FORBIDDEN, FORBIDDEN, NO_PROTECTION, FORBIDDEN,
			      enable ? FORBIDDEN:NO_PROTECTION);
	emi_mpu_set_protection(&region_info);
}
#endif
