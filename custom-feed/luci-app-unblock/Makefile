# SPDX-License-Identifier: Apache-2.0

include $(TOPDIR)/rules.mk

LUCI_TITLE:=LuCI support for unblock
LUCI_DESCRIPTION:=Status and settings of unblock (routing of ISP-blocked addresses through another exit)
LUCI_DEPENDS:=+luci-base +unblock
LUCI_PKGARCH:=all

PKG_VERSION:=1.0
PKG_RELEASE:=2
PKG_LICENSE:=Apache-2.0

include $(TOPDIR)/feeds/luci/luci.mk

# call BuildPackage - OpenWrt buildroot signature
