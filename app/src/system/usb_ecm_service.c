/* SPDX-License-Identifier: Apache-2.0 */
/* SPDX-FileCopyrightText: Copyright The Kabot Project Contributors */

#include "system/usb_ecm_service.h"

#include <errno.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_ip.h>
#include <zephyr/usb/usbd.h>

LOG_MODULE_REGISTER(usb_ecm_service, LOG_LEVEL_DBG);

USBD_DEVICE_DEFINE(kabot_usbd, DEVICE_DT_GET(DT_NODELABEL(zephyr_udc0)), 0x303a, 0x8473);
USBD_DESC_LANG_DEFINE(kabot_usb_lang);
USBD_DESC_MANUFACTURER_DEFINE(kabot_usb_mfr, "kabot.io");
USBD_DESC_PRODUCT_DEFINE(kabot_usb_product, "Robot Ethernet Interface");
USBD_CONFIGURATION_DEFINE(kabot_usb_fs_config, 0, 250, NULL);

static int configure_usb_device(void)
{
	int rc = usbd_add_descriptor(&kabot_usbd, &kabot_usb_lang);
	if (rc != 0) {
		LOG_ERR("Failed to add USB language descriptor: %d", rc);
		return rc;
	}

	rc = usbd_add_descriptor(&kabot_usbd, &kabot_usb_mfr);
	if (rc != 0) {
		LOG_ERR("Failed to add USB manufacturer descriptor: %d", rc);
		return rc;
	}

	rc = usbd_add_descriptor(&kabot_usbd, &kabot_usb_product);
	if (rc != 0) {
		LOG_ERR("Failed to add USB product descriptor: %d", rc);
		return rc;
	}

	rc = usbd_add_configuration(&kabot_usbd, USBD_SPEED_FS, &kabot_usb_fs_config);
	if (rc != 0) {
		LOG_ERR("Failed to add USB configuration: %d", rc);
		return rc;
	}

	rc = usbd_register_class(&kabot_usbd, "cdc_ecm_0", USBD_SPEED_FS, 1);
	if (rc != 0) {
		LOG_ERR("Failed to register USB ECM class: %d", rc);
		return rc;
	}

	return usbd_init(&kabot_usbd);
}

int usb_ecm_service_init(void)
{
	const struct device *dev = DEVICE_DT_GET(DT_NODELABEL(cdc_ecm_eth0));
	struct net_in_addr addr;
	struct net_in_addr mask;
	struct net_if *iface;
	int rc;

	if (!device_is_ready(dev)) {
		return -ENODEV;
	}

	iface = net_if_lookup_by_dev(dev);
	if (iface == NULL) {
		return -ENODEV;
	}

	rc = net_addr_pton(NET_AF_INET, "10.42.0.100", &addr);
	if (rc < 0) {
		return rc;
	}

	rc = net_addr_pton(NET_AF_INET, "255.255.255.0", &mask);
	if (rc < 0) {
		return rc;
	}

	rc = configure_usb_device();
	if (rc != 0) {
		return rc;
	}

	if (net_if_ipv4_addr_add(iface, &addr, NET_ADDR_MANUAL, 0) == NULL) {
		rc = -ENOMEM;
		goto shutdown;
	}

	if (!net_if_ipv4_set_netmask_by_addr(iface, &addr, &mask)) {
		rc = -EIO;
		goto remove_addr;
	}

	rc = usbd_enable(&kabot_usbd);
	if (rc != 0) {
		goto remove_addr;
	}

	LOG_INF("USB ECM enabled with IPv4 address 192.168.77.1/24");
	return 0;

remove_addr:
	if (!net_if_ipv4_addr_rm(iface, &addr)) {
		LOG_ERR("Failed to remove USB ECM IPv4 address after initialization failure");
	}
shutdown:
	if (usbd_shutdown(&kabot_usbd) != 0) {
		LOG_ERR("Failed to shut down USB device after initialization failure");
	}
	return rc;
}
