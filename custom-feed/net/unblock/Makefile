# SPDX-License-Identifier: GPL-2.0-only

include $(TOPDIR)/rules.mk

PKG_NAME:=unblock
PKG_VERSION:=1.0
PKG_RELEASE:=3
PKG_LICENSE:=GPL-2.0-only

include $(INCLUDE_DIR)/package.mk

define Package/unblock
  SECTION:=net
  CATEGORY:=Network
  SUBMENU:=Routing and Redirection
  TITLE:=Route ISP-blocked addresses through another exit
  DEPENDS:=+curl +firewall4 +kmod-nft-core +kmod-nf-log
endef

define Package/unblock/description
  Routes the addresses an ISP blocks through another exit (a VPN, another
  line), from lists published on the web and from a detector of answers that
  don't come from the real server. Generic: sources, detectors and checks are
  configured for each case (see /usr/share/unblock/examples).
endef

define Package/unblock/conffiles
/etc/config/unblock
endef

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
	$(CP) ./src/* $(PKG_BUILD_DIR)/
endef

define Build/Compile
	$(MAKE) -C $(PKG_BUILD_DIR) CC="$(TARGET_CC)" \
		CFLAGS="$(TARGET_CFLAGS)" LDFLAGS="$(TARGET_LDFLAGS)" unblockd
endef

define Package/unblock/install
	$(INSTALL_DIR) $(1)/usr/sbin
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/unblockd $(1)/usr/sbin/
	$(INSTALL_DIR) $(1)/etc/init.d
	$(INSTALL_BIN) ./files/unblock.init $(1)/etc/init.d/unblock
	$(INSTALL_DIR) $(1)/etc/config
	$(INSTALL_CONF) ./files/unblock.config $(1)/etc/config/unblock
	$(INSTALL_DIR) $(1)/etc/hotplug.d/iface
	$(INSTALL_DATA) ./files/unblock.hotplug $(1)/etc/hotplug.d/iface/90-unblock
	$(INSTALL_DIR) $(1)/usr/share/nftables.d/chain-pre/forward
	$(INSTALL_DATA) ./files/fw4/chain-pre/forward/30-unblock.nft \
		$(1)/usr/share/nftables.d/chain-pre/forward/
	$(INSTALL_DIR) $(1)/usr/share/nftables.d/chain-pre/srcnat
	$(INSTALL_DATA) ./files/fw4/chain-pre/srcnat/30-unblock.nft \
		$(1)/usr/share/nftables.d/chain-pre/srcnat/
	$(INSTALL_DIR) $(1)/usr/libexec/unblock
	$(INSTALL_BIN) ./files/unblock.example $(1)/usr/libexec/unblock/example
	$(INSTALL_DIR) $(1)/usr/share/unblock/examples
	$(INSTALL_DATA) ./files/examples/* $(1)/usr/share/unblock/examples/
endef

define Package/unblock/postinst
#!/bin/sh
[ -n "$$IPKG_INSTROOT" ] || fw4 reload 2>/dev/null
exit 0
endef

define Package/unblock/postrm
#!/bin/sh
[ -n "$$IPKG_INSTROOT" ] || fw4 reload 2>/dev/null
exit 0
endef

$(eval $(call BuildPackage,unblock))
