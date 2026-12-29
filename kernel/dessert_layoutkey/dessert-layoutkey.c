// SPDX-License-Identifier: GPL-2.0
/*
 * dessert-layoutkey: Alt+Shift or Ctrl+Shift switches the keyboard layout, as in Windows.
 *
 * Android has a key for that (KEY_LANGUAGE, LANGUAGE_SWITCH in Google's Generic.kl), but no setting that puts it on two modifier keys. This module
 * watches every keyboard with letters. When exactly the two keys of the chord were down together and both are up again, it presses KEY_LANGUAGE on
 * an input device of its own. Any other key in between (Alt+Shift+Tab, Ctrl+Shift+T) cancels it, and nothing is taken away from the keyboards: apps
 * get the same keys as before.
 *
 * The left Alt only: the right one is AltGr on many layouts, and AltGr+Shift types letters there.
 */
#include <linux/input.h>
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/workqueue.h>

#define LK_NAME "Project Dessert x86 layout switch"

static char *chord = "alt";
module_param(chord, charp, 0444);
MODULE_PARM_DESC(chord, "alt: Alt+Shift, ctrl: Ctrl+Shift");

enum { LK_SHIFT_L = BIT(0), LK_SHIFT_R = BIT(1), LK_FIRST_L = BIT(2), LK_FIRST_R = BIT(3) };
#define LK_SHIFT (LK_SHIFT_L | LK_SHIFT_R)
#define LK_FIRST (LK_FIRST_L | LK_FIRST_R)

struct lk_keyboard {
	struct input_handle handle;
	unsigned int held;	/* which keys of the chord are down */
	bool spoiled;		/* another key was pressed since the first of them went down */
	bool complete;		/* both were down together */
};

static struct input_dev *lk_dev;
static bool lk_ctrl;

static void lk_work_fn(struct work_struct *work)
{
	input_report_key(lk_dev, KEY_LANGUAGE, 1);
	input_sync(lk_dev);
	input_report_key(lk_dev, KEY_LANGUAGE, 0);
	input_sync(lk_dev);
}
static DECLARE_WORK(lk_work, lk_work_fn);

static unsigned int lk_bit(unsigned int code)
{
	switch (code) {
	case KEY_LEFTSHIFT:
		return LK_SHIFT_L;
	case KEY_RIGHTSHIFT:
		return LK_SHIFT_R;
	case KEY_LEFTALT:
		return lk_ctrl ? 0 : LK_FIRST_L;
	case KEY_LEFTCTRL:
		return lk_ctrl ? LK_FIRST_L : 0;
	case KEY_RIGHTCTRL:
		return lk_ctrl ? LK_FIRST_R : 0;
	}
	return 0;
}

/* Is a modifier down that does not belong to the chord? It may have gone down first: Ctrl, then Alt+Shift. */
static bool lk_other_modifier(struct input_dev *dev)
{
	static const unsigned int keys[] = { KEY_LEFTCTRL, KEY_RIGHTCTRL, KEY_LEFTALT, KEY_RIGHTALT, KEY_LEFTMETA, KEY_RIGHTMETA };
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(keys); i++)
		if (!lk_bit(keys[i]) && test_bit(keys[i], dev->key))
			return true;
	return false;
}

/* Runs under the keyboard's event lock, so the key is sent from a work item: two devices' locks are never nested. */
static void lk_event(struct input_handle *handle, unsigned int type, unsigned int code, int value)
{
	struct lk_keyboard *kb = container_of(handle, struct lk_keyboard, handle);
	unsigned int bit;

	if (type != EV_KEY || value > 1)	/* 2: a key that is held repeats */
		return;
	bit = lk_bit(code);
	if (!bit) {
		if (value)
			kb->spoiled = true;
		return;
	}
	if (value) {
		if (!kb->held) {
			kb->spoiled = lk_other_modifier(handle->dev);
			kb->complete = false;
		}
		kb->held |= bit;
		if ((kb->held & LK_SHIFT) && (kb->held & LK_FIRST))
			kb->complete = true;
		return;
	}
	if (!(kb->held & bit))		/* it was down before the module came */
		return;
	kb->held &= ~bit;
	if (!kb->held && kb->complete && !kb->spoiled)
		schedule_work(&lk_work);
}

static bool lk_match(struct input_handler *handler, struct input_dev *dev)
{
	return dev != lk_dev && test_bit(KEY_A, dev->keybit) && test_bit(KEY_LEFTSHIFT, dev->keybit) &&
	       test_bit(lk_ctrl ? KEY_LEFTCTRL : KEY_LEFTALT, dev->keybit);
}

static int lk_connect(struct input_handler *handler, struct input_dev *dev, const struct input_device_id *id)
{
	struct lk_keyboard *kb;
	int error;

	kb = kzalloc(sizeof(*kb), GFP_KERNEL);
	if (!kb)
		return -ENOMEM;
	kb->handle.dev = dev;
	kb->handle.handler = handler;
	kb->handle.name = "dessert-layoutkey";
	error = input_register_handle(&kb->handle);
	if (error)
		goto err_free;
	error = input_open_device(&kb->handle);
	if (error)
		goto err_unregister;
	return 0;

err_unregister:
	input_unregister_handle(&kb->handle);
err_free:
	kfree(kb);
	return error;
}

static void lk_disconnect(struct input_handle *handle)
{
	input_close_device(handle);
	input_unregister_handle(handle);
	kfree(container_of(handle, struct lk_keyboard, handle));
}

static const struct input_device_id lk_ids[] = {
	{ .flags = INPUT_DEVICE_ID_MATCH_EVBIT, .evbit = { BIT_MASK(EV_KEY) } },
	{ },
};

static struct input_handler lk_handler = {
	.event = lk_event,
	.match = lk_match,
	.connect = lk_connect,
	.disconnect = lk_disconnect,
	.name = "dessert-layoutkey",
	.id_table = lk_ids,
};

static int __init lk_init(void)
{
	int error;

	if (!strcmp(chord, "ctrl"))
		lk_ctrl = true;
	else if (strcmp(chord, "alt"))
		return -EINVAL;
	lk_dev = input_allocate_device();
	if (!lk_dev)
		return -ENOMEM;
	lk_dev->name = LK_NAME;
	lk_dev->phys = "dessert-layoutkey/input0";
	lk_dev->id.bustype = BUS_HOST;
	input_set_capability(lk_dev, EV_KEY, KEY_LANGUAGE);
	error = input_register_device(lk_dev);
	if (error) {
		input_free_device(lk_dev);
		return error;
	}
	error = input_register_handler(&lk_handler);
	if (error)
		input_unregister_device(lk_dev);
	return error;
}

static void __exit lk_exit(void)
{
	input_unregister_handler(&lk_handler);	/* no new events after this */
	cancel_work_sync(&lk_work);
	input_unregister_device(lk_dev);
}

module_init(lk_init);
module_exit(lk_exit);
MODULE_DESCRIPTION("Project Dessert x86: Alt+Shift or Ctrl+Shift switches the keyboard layout");
MODULE_LICENSE("GPL");
