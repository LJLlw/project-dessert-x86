#!/usr/bin/env python3
"""Bluetooth fixes for Android's stack. Run in dessert-kbuild:
    python3 kernel/isa_emu_patch/bt_fixes.py [KERNEL_SRC]        (default /build/src)
Only bluetooth.ko and btusb.ko change (and a quirk number in hci.h, two fields in hci_core.h). Idempotent; an anchor that is not found exactly once aborts without touching that file.

1. bluetooth: some controllers without LE ISO support list "LE Read Buffer Size v2" (supported commands octet 41 bit 5) and then refuse it
   with Unknown HCI Command: Intel Wireless-AC 9560 (8087:0aaa) and Qualcomm WCN6855 (0489:e0d0). Linux only sends v2 to a controller with
   ISO (iso_capable(), hci_sync.c), but Google's stack, on the HCI user channel, sends it whenever the bit is set and aborts on the
   reply ("le_read_buffer_size_v2_handler: Complete view is invalid"): Bluetooth never turns on. Follow Linux's rule there too: clear the
   bit in the Read Local Supported Commands reply when the controller has no ISO, so the stack uses v1. Nothing else changes.
   The LE features are known by then: the user channel can only be opened after the kernel's own first setup of the controller.
   Found by sherazp995 on a ThinkPad X13 Gen 2 AMD; written anew here. CapivaOS fixes the same in its own Bluetooth stack
   (ed81b5b15, confirmed there on an IdeaPad with the 9560); ours is Google's, closed.
2. btusb: Barrot dongles (33fa:*) have no remote wakeup and do not answer HCI Reset after an autosuspend until they are replugged
   ("Opcode 0x1003 tx timeout"). Leave autosuspend off for that vendor only (CapivaOS 5a9fe178c turns it off for every adapter).
3. bluetooth: dongles sold as "CSR8510" (0a12:0001 clones) list commands they never answer, and answer nothing more after one of them.
   btusb_setup_csr() finds them and sets quirks, but Android's stack on the user channel does not see quirks: clear those commands in the
   Read Local Supported Commands reply (CapivaOS does it in its Bluetooth stack, their issue 513). The voice setting quirk is set for
   these clones only.
4. btusb: Intel AX201 (8087:0026) loses its firmware in S3 (DEEP_SLEEP); the reset-resume of the old device then costs about 22 s at every
   wake. Without USB persist it is found anew after a lost power session, and set up as at boot (gbOS issue 168). s2idle keeps the power
   session, so nothing changes there.
5. bluetooth, btusb: the Intel 9560 family (8087:0aaa) says it can resolve private addresses itself (LL Privacy), but its firmware crashes
   with "Hardware error 0x0c" at random once the host fills its resolving list. Android fills it for paired LE devices that sent an
   identity key (mice, keyboards), and its stack aborts on the error: every Bluetooth device drops (issue 125, IdeaPad 82QD). Clear the
   feature bit in the LE Read Local Supported Features reply for this chip, so the stack resolves addresses itself and never touches the
   list. Cause and the same cure for Linux's own stack: Diego Francio's series on linux-bluetooth (2026-10-27, not merged; same chip,
   Logitech LE devices, 9 hours without the error) and saviocmc/bluetooth-disable-ll-privacy-dkms. Written anew for the user channel.
   Price: an LE device that reconnects from a changing private address may need to be connected by hand on this chip.
6. bluetooth: Google's HAL resets the chip through /sys/class/bluetooth/hciN/reset when its stack crashed. After S3 the chip has lost its
   firmware and is a new device; the stack crashes because of that, and the reset then hits the kernel's own setup in the middle of the
   firmware download ("command 0xfc09 tx timeout"). The chip does not answer again (HP Elite x2 1012 G2, 8087:0a2b, report 60821991:
   three quick sleeps, HAL reset 0.7 s after the setup began). A reset written during the first setup now waits for its end, and is
   dropped when the setup worked: the chip is as fresh as after a reset. When the setup failed, the reset is done as before.
7. bluetooth: Qualcomm's QCA6174 (Surface Go, 0cf3:e302) answers LE Set Random Address twice. Android's stack waits for one answer at a time
   and aborts on any other, at every start: Bluetooth turns itself off and on in a loop. Remember the commands the user channel sent, and
   turn an answer to none of them into the empty answer (opcode 0) that a controller may send at any time: the stack takes the number of
   free command slots from it and nothing else. Found by CapivaOS (issue 556), which drops the event in its own Bluetooth stack; ours is
   Google's, closed."""
import sys

root = (sys.argv[1] if len(sys.argv) > 1 else '/build/src').rstrip('/')


def edit(path, changes):
    p = root + '/' + path
    s = open(p).read()
    if 'dessert: ' + changes[0] in s:
        print('already applied: ' + changes[0])
        return
    for old, new in changes[1]:
        if s.count(old) != 1:
            sys.exit('ANCHOR NOT FOUND exactly once in ' + path + ': ' + old[:80])
        s = s.replace(old, new)
    open(p, 'w').write(s)
    print('applied: ' + changes[0])


edit('net/bluetooth/hci_core.c', ('hide LE Read Buffer Size v2 without ISO', [
    ('static void hci_rx_work(struct work_struct *work)\n{',
     '''/* The answer to a command, if SKB is that and has at least SIZE bytes after its status; else NULL. */
static u8 *hci_user_channel_answer(struct sk_buff *skb, u16 opcode, size_t size)
{
	const size_t status = HCI_EVENT_HDR_SIZE + sizeof(struct hci_ev_cmd_complete);

	if (hci_skb_pkt_type(skb) != HCI_EVENT_PKT || skb->len < status + 1 + size || skb->data[0] != HCI_EV_CMD_COMPLETE)
		return NULL;
	if (get_unaligned_le16(skb->data + HCI_EVENT_HDR_SIZE + 1) != opcode)
		return NULL;
	return skb->data + status + 1;
}

/* dessert: hide LE Read Buffer Size v2 without ISO from the user channel. Some controllers list it and then refuse it, which Android's
 * stack does not survive; Linux only uses it with ISO.
 */
static void hci_user_channel_no_iso(struct hci_dev *hdev, struct sk_buff *skb)
{
	u8 *commands = hci_user_channel_answer(skb, HCI_OP_READ_LOCAL_COMMANDS, 42);

	if (commands && (commands[41] & BIT(5)) && !iso_capable(hdev)) {
		commands[41] &= ~BIT(5);
		bt_dev_info(hdev, "no LE ISO: the user channel is not told of LE Read Buffer Size v2");
	}
}

static void hci_rx_work(struct work_struct *work)
{'''),
    ('''		if (atomic_read(&hdev->promisc)) {
''', '''		if (hci_dev_test_flag(hdev, HCI_USER_CHANNEL) &&
		    !test_bit(HCI_INIT, &hdev->flags))
			hci_user_channel_no_iso(hdev, skb);

		if (atomic_read(&hdev->promisc)) {
'''),
]))

edit('drivers/bluetooth/btusb.c', ('Barrot dongles stay awake', [
    ('''	if (enable_autosuspend)
		usb_enable_autosuspend(data->udev);

	data->poll_sync''', '''	/* dessert: Barrot dongles stay awake: after an autosuspend they never answer HCI Reset again */
	if (enable_autosuspend &&
	    le16_to_cpu(data->udev->descriptor.idVendor) != 0x33fa)
		usb_enable_autosuspend(data->udev);

	data->poll_sync'''),
]))

edit('net/bluetooth/hci_core.c', ('hide the commands a CSR clone never answers', [
    ('static void hci_rx_work(struct work_struct *work)\n{',
     '''/* dessert: hide the commands a CSR clone never answers from the user channel, those btusb_setup_csr() sets quirks for:
 * delete stored link key, read and write default erroneous data reporting, read voice setting, read page scan type.
 */
static void hci_user_channel_csr_clone(struct hci_dev *hdev, struct sk_buff *skb)
{
	u8 *commands = hci_user_channel_answer(skb, HCI_OP_READ_LOCAL_COMMANDS, 19);

	if (!commands || !hci_test_quirk(hdev, HCI_QUIRK_BROKEN_READ_VOICE_SETTING))
		return;
	commands[6] &= ~0x80;
	commands[9] &= ~0x04;
	commands[13] &= ~0x01;
	commands[18] &= ~0x0c;
	bt_dev_info(hdev, "CSR clone: hiding the commands it never answers from the user channel");
}

static void hci_rx_work(struct work_struct *work)
{'''),
    ('''		    !test_bit(HCI_INIT, &hdev->flags))
			hci_user_channel_no_iso(hdev, skb);
''', '''		    !test_bit(HCI_INIT, &hdev->flags)) {
			hci_user_channel_no_iso(hdev, skb);
			hci_user_channel_csr_clone(hdev, skb);
		}
'''),
]))

edit('drivers/bluetooth/btusb.c', ('AX201 without USB persist', [
    ('''	if (id->driver_info & BTUSB_INTEL_COMBINED) {
		err = btintel_configure_setup(hdev, btusb_driver.name);
''', '''	/* dessert: AX201 without USB persist: S3 takes its firmware, and a reset-resume of the old device costs 22 s */
	if (le16_to_cpu(data->udev->descriptor.idVendor) == 0x8087 &&
	    le16_to_cpu(data->udev->descriptor.idProduct) == 0x0026)
		data->udev->persist_enabled = 0;

	if (id->driver_info & BTUSB_INTEL_COMBINED) {
		err = btintel_configure_setup(hdev, btusb_driver.name);
'''),
]))

edit('include/net/bluetooth/hci.h', ('quirk for a broken LL Privacy', [
    ('\n\t__HCI_NUM_QUIRKS,\n', '''
	/* dessert: quirk for a broken LL Privacy: the controller claims it, but crashes once its resolving list is used.
	 * Must be set before hci_register_dev.
	 */
	HCI_QUIRK_BROKEN_LL_PRIVACY,

	__HCI_NUM_QUIRKS,
'''),
]))

edit('drivers/bluetooth/btusb.c', ('Intel 9560 without LL Privacy', [
    ('''		data->udev->persist_enabled = 0;

	if (id->driver_info & BTUSB_INTEL_COMBINED) {
''', '''		data->udev->persist_enabled = 0;

	/* dessert: Intel 9560 without LL Privacy: its firmware stops with hardware error 0x0c once the resolving list is used */
	if (le16_to_cpu(data->udev->descriptor.idVendor) == 0x8087 &&
	    le16_to_cpu(data->udev->descriptor.idProduct) == 0x0aaa)
		hci_set_quirk(hdev, HCI_QUIRK_BROKEN_LL_PRIVACY);

	if (id->driver_info & BTUSB_INTEL_COMBINED) {
'''),
]))

edit('net/bluetooth/hci_core.c', ('hide LL Privacy where it crashes', [
    ('static void hci_rx_work(struct work_struct *work)\n{',
     '''/* dessert: hide LL Privacy where it crashes the controller, from the user channel: Android then resolves private addresses itself
 * and leaves the resolving list alone.
 */
static void hci_user_channel_ll_privacy(struct hci_dev *hdev, struct sk_buff *skb)
{
	u8 *features = hci_user_channel_answer(skb, HCI_OP_LE_READ_LOCAL_FEATURES, 1);

	/* features[-1]: the status, 0 is success */
	if (!features || features[-1] || !(features[0] & HCI_LE_LL_PRIVACY) ||
	    !hci_test_quirk(hdev, HCI_QUIRK_BROKEN_LL_PRIVACY))
		return;
	features[0] &= ~HCI_LE_LL_PRIVACY;
	bt_dev_info(hdev, "hiding LL Privacy from the user channel (it crashes this controller)");
}

static void hci_rx_work(struct work_struct *work)
{'''),
    ('\t\t\thci_user_channel_csr_clone(hdev, skb);\n',
     '\t\t\thci_user_channel_csr_clone(hdev, skb);\n\t\t\thci_user_channel_ll_privacy(hdev, skb);\n'),
]))

edit('net/bluetooth/hci_sysfs.c', ('no reset from user space during the first setup', [
    ('static ssize_t reset_store(struct device *dev,', '''/* dessert: no reset from user space during the first setup: it would cut off the firmware download, and some chips never answer again.
 * Waits for the setup to end. True when it worked: the controller is as fresh as after a reset. HCI_SETUP stays set when it failed.
 */
static bool hci_reset_not_needed(struct hci_dev *hdev)
{
	int tries = 0;

	if (!hci_dev_test_flag(hdev, HCI_SETUP))
		return false;
	while (work_busy(&hdev->power_on)) {
		if (hci_dev_test_flag(hdev, HCI_UNREGISTER))
			return true;
		if (++tries > 500 || msleep_interruptible(20))
			return false;
	}
	if (hci_dev_test_flag(hdev, HCI_SETUP))
		return false;
	bt_dev_info(hdev, "just set up, reset from user space not needed");
	return true;
}

static ssize_t reset_store(struct device *dev,'''),
    ('\tif (hdev->reset)\n\t\thdev->reset(hdev);\n\n\treturn count;', '\tif (hdev->reset && !hci_reset_not_needed(hdev))\n\t\thdev->reset(hdev);\n\n\treturn count;'),
    ('#include <linux/module.h>\n', '#include <linux/delay.h>\n#include <linux/module.h>\n'),
]))

edit('include/net/bluetooth/hci_core.h', ('the commands the user channel waits for', [
    ('	struct hci_drv		*hci_drv;\n', '''	struct hci_drv		*hci_drv;

	/* dessert: the commands the user channel waits for an answer to; more than fit: count is one higher, nothing is filtered */
	__u16			user_sent[8];
	__u8			user_sent_count;
'''),
]))

edit('net/bluetooth/hci_core.c', ('an answer nobody waits for becomes an empty one', [
    ('static void hci_tx_work(struct work_struct *work)\n{',
     '''#define HCI_OP_HOST_NUM_COMP_PKTS 0x0c35	/* has no answer */

/* The user channel sends a command. Runs on hdev->workqueue like hci_user_channel_unasked(), one work at a time: needs no lock. */
static void hci_user_channel_sent(struct hci_dev *hdev, struct sk_buff *skb)
{
	u16 opcode;

	if (hci_skb_pkt_type(skb) != HCI_COMMAND_PKT || skb->len < HCI_COMMAND_HDR_SIZE)
		return;
	opcode = get_unaligned_le16(skb->data);
	if (opcode == HCI_OP_HOST_NUM_COMP_PKTS)
		return;
	/* nothing sent before a reset matters after it */
	if (opcode == HCI_OP_RESET)
		hdev->user_sent_count = 0;
	if (hdev->user_sent_count < ARRAY_SIZE(hdev->user_sent))
		hdev->user_sent[hdev->user_sent_count++] = opcode;
	else
		hdev->user_sent_count = ARRAY_SIZE(hdev->user_sent) + 1;
}

/* dessert: an answer nobody waits for becomes an empty one. Android's stack aborts on a second answer to the same command (QCA6174). */
static void hci_user_channel_unasked(struct hci_dev *hdev, struct sk_buff *skb)
{
	unsigned int at, i;
	u16 opcode;

	if (hci_skb_pkt_type(skb) != HCI_EVENT_PKT || skb->len < HCI_EVENT_HDR_SIZE)
		return;
	if (skb->data[0] == HCI_EV_CMD_COMPLETE)
		at = HCI_EVENT_HDR_SIZE + 1;	/* after the number of free slots */
	else if (skb->data[0] == HCI_EV_CMD_STATUS)
		at = HCI_EVENT_HDR_SIZE + 2;	/* after status and free slots */
	else
		return;
	if (skb->len < at + 2 || hdev->user_sent_count > ARRAY_SIZE(hdev->user_sent))
		return;
	opcode = get_unaligned_le16(skb->data + at);
	if (opcode == HCI_OP_NOP)
		return;
	for (i = 0; i < hdev->user_sent_count; i++) {
		if (hdev->user_sent[i] == opcode) {
			hdev->user_sent[i] = hdev->user_sent[--hdev->user_sent_count];
			return;
		}
	}
	bt_dev_warn(hdev, "opcode 0x%4.4x answered, but nobody waits for it: the user channel gets an empty answer", opcode);
	put_unaligned_le16(HCI_OP_NOP, skb->data + at);
	if (skb->data[0] == HCI_EV_CMD_COMPLETE) {
		skb->data[1] = at + 2 - HCI_EVENT_HDR_SIZE;
		skb_trim(skb, at + 2);
	}
}

static void hci_tx_work(struct work_struct *work)
{'''),
    ('''	while ((skb = skb_dequeue(&hdev->raw_q)))
		hci_send_frame(hdev, skb);
''', '''	while ((skb = skb_dequeue(&hdev->raw_q))) {
		if (hci_dev_test_flag(hdev, HCI_USER_CHANNEL))
			hci_user_channel_sent(hdev, skb);
		hci_send_frame(hdev, skb);
	}
'''),
    ('''			hci_user_channel_ll_privacy(hdev, skb);
		}
''', '''			hci_user_channel_ll_privacy(hdev, skb);
			hci_user_channel_unasked(hdev, skb);
		}
'''),
]))
