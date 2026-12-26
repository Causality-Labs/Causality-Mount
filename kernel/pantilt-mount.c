// SPDX-License-Identifier: GPL-2.0-only
#include <linux/init.h>
#include <linux/module.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/poll.h>
#include <linux/device.h>
#include <linux/uaccess.h>
#include <linux/kfifo.h>
#include <linux/mutex.h>
#include <linux/wait.h>
#include <linux/rpmsg.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include "pantilt-mount-ioctl.h"
#include "pantilt_message.h"


#define PANTILT_MOUNT "pantilt-mount"
#define PANTILT_FIFO_RECORDS 64

struct pantilt_dev {
	struct rpmsg_device *rpdev;
	struct cdev cdev;
	struct mutex lock;
	spinlock_t state_lock;
	struct pantilt_state state;
	bool have_state;
	u16 sequence;
	wait_queue_head_t readq;
	DECLARE_KFIFO(fifo, pt_tel_t, PANTILT_FIFO_RECORDS);
};

static dev_t pantilt_devt;
static struct class *pantilt_class;


static int pantilt_open(struct inode *inode, struct file *filp)
{
	struct pantilt_dev *dev = container_of(inode->i_cdev, struct pantilt_dev, cdev);
	unsigned long flags;

	filp->private_data = dev;

	/* Start with fresh telemetry, not records from before we opened. */
	spin_lock_irqsave(&dev->state_lock, flags);
	kfifo_reset(&dev->fifo);
	spin_unlock_irqrestore(&dev->state_lock, flags);

	pr_info(PANTILT_MOUNT ": open\n");

	return 0;
}

static int pantilt_release(struct inode *inode, struct file *filp)
{
	pr_info(PANTILT_MOUNT ": release\n");
	return 0;
}

static int pantilt_send(struct pantilt_dev *dev, pt_cmd_t *cmd)
{
	cmd->header.version = PT_PROTOCOL_VERSION;
	cmd->header.sequence = dev->sequence++;

	return rpmsg_send(dev->rpdev->ept, cmd, sizeof(*cmd));
}

static int pantilt_send_ctrl(struct pantilt_dev *dev, u8 ctrl)
{
	pt_cmd_t cmd = {
		.header.opcode = PT_OP_CTRL,
		.payload.ctrl.ctrl = ctrl,
	};

	return pantilt_send(dev, &cmd);
}

static long pantilt_unlocked_ioctl(struct file *filp, unsigned int cmd, unsigned long arg)
{
	struct pantilt_dev *dev = filp->private_data;
	void __user *uarg = (void __user *)arg;
	struct pantilt_pos pos;
	struct pantilt_speed speed;
	pt_cmd_t msg = {0};
	struct pantilt_state state;
	unsigned long flags;
	bool have_state;
	long ret = 0;

	if (mutex_lock_interruptible(&dev->lock))
		return -ERESTARTSYS;

	switch (cmd) {

	case PANTILT_ENABLE:
		ret = pantilt_send_ctrl(dev, PT_CTRL_ENABLE);
		break;

	case PANTILT_DISABLE:
		ret = pantilt_send_ctrl(dev, PT_CTRL_DISABLE);
		break;

	case PANTILT_HOME:
		ret = pantilt_send_ctrl(dev, PT_CTRL_HOME);
		break;

	case PANTILT_SET_POS:
		if (copy_from_user(&pos, uarg, sizeof(pos))) {
			ret = -EFAULT;
			break;
		}

		msg.header.opcode = PT_OP_MOVE;
		msg.payload.position.pan_cdeg = pos.pan_cdeg;
		msg.payload.position.tilt_cdeg = pos.tilt_cdeg;
		ret = pantilt_send(dev, &msg);
		break;

	case PANTILT_SET_SPEED:
		if (copy_from_user(&speed, uarg, sizeof(speed))) {
			ret = -EFAULT;
			break;
		}

		/* The firmware drops bad speeds silently, so reject them here. */
		if (speed.pan_step_cdeg < PANTILT_SPEED_MIN_CDEG ||
		    speed.pan_step_cdeg > PANTILT_SPEED_MAX_CDEG) {
			ret = -EINVAL;
			break;
		}

		if (speed.tilt_step_cdeg < PANTILT_SPEED_MIN_CDEG ||
		    speed.tilt_step_cdeg > PANTILT_SPEED_MAX_CDEG) {
			ret = -EINVAL;
			break;
		}

		msg.header.opcode = PT_OP_SPEED;
		msg.payload.speed.pan_step_cdeg = speed.pan_step_cdeg;
		msg.payload.speed.tilt_step_cdeg = speed.tilt_step_cdeg;
		ret = pantilt_send(dev, &msg);
		break;

	case PANTILT_GET_STATE:
		spin_lock_irqsave(&dev->state_lock, flags);
		state = dev->state;
		have_state = dev->have_state;
		spin_unlock_irqrestore(&dev->state_lock, flags);

		if (!have_state)
			ret = -ENODATA;
		else if (copy_to_user(uarg, &state, sizeof(state)))
			ret = -EFAULT;
		break;

	default:
		ret = -ENOTTY;
		break;
	}

	mutex_unlock(&dev->lock);

	return ret;
}

static ssize_t pantilt_read(struct file *filp, char __user *buf, size_t count, loff_t *ppos)
{
	struct pantilt_dev *dev = filp->private_data;
	pt_tel_t tel;
	unsigned long flags;
	int got_data;

	if (count < sizeof(tel))
		return -EINVAL;

	for (;;) {
		spin_lock_irqsave(&dev->state_lock, flags);
		got_data = kfifo_get(&dev->fifo, &tel);
		spin_unlock_irqrestore(&dev->state_lock, flags);

		if (got_data)
			break;

		if (filp->f_flags & O_NONBLOCK)
			return -EAGAIN;

		/* Sleep until the callback adds a record. Ctrl+C aborts. */
		if (wait_event_interruptible(dev->readq, !kfifo_is_empty(&dev->fifo)))
			return -ERESTARTSYS;
	}

	if (copy_to_user(buf, &tel, sizeof(tel)))
		return -EFAULT;

	return sizeof(tel);
}

static __poll_t pantilt_poll(struct file *filp, struct poll_table_struct *wait)
{
	struct pantilt_dev *dev = filp->private_data;

	poll_wait(filp, &dev->readq, wait);

	if (!kfifo_is_empty(&dev->fifo))
		return EPOLLIN | EPOLLRDNORM;

	return 0;
}

static int pantilt_rpmsg_cb(struct rpmsg_device *rpdev, void *data, int len,
			    void *priv, u32 src)
{
	struct pantilt_dev *dev = dev_get_drvdata(&rpdev->dev);
	const pt_tel_t *tel = data;
	unsigned long flags;

	/* Telemetry can arrive before probe() has finished. */
	if (!dev)
		return 0;

	if (len != sizeof(*tel) ||
	    tel->header.version != PT_PROTOCOL_VERSION ||
	    tel->header.opcode != PT_OP_TELEMETRY) {
		dev_warn_ratelimited(&rpdev->dev, "ignoring bad message, %d bytes\n", len);
		return 0;
	}

	spin_lock_irqsave(&dev->state_lock, flags);

	dev->state.pan_cdeg = tel->pan_cdeg;
	dev->state.tilt_cdeg = tel->tilt_cdeg;
	dev->state.timestamp_ms = tel->timestamp_ms;
	dev->state.status = tel->status;
	dev->state.sequence = tel->header.sequence;
	dev->have_state = true;

	/* Full: drop the oldest record to make room for this one. */
	if (kfifo_is_full(&dev->fifo))
		kfifo_skip(&dev->fifo);

	kfifo_put(&dev->fifo, *tel);

	spin_unlock_irqrestore(&dev->state_lock, flags);

	wake_up_interruptible(&dev->readq);

	return 0;
}

static const struct file_operations pantilt_fops = {
	.owner = THIS_MODULE,
	.open = pantilt_open,
	.release = pantilt_release,
	.unlocked_ioctl = pantilt_unlocked_ioctl,
	.compat_ioctl = compat_ptr_ioctl,
	.read = pantilt_read,
	.poll = pantilt_poll,
};

static int pantilt_rpmsg_probe(struct rpmsg_device *rpdev)
{
	pt_cmd_t probe_cmd = {
		.header = {
			.version = PT_PROTOCOL_VERSION,
			.opcode = PT_OP_PROBE,
		},
	};
	struct pantilt_dev *pt_dev;
	struct device *node;
	int ret;

	pt_dev = kzalloc(sizeof(struct pantilt_dev), GFP_KERNEL);
	if (!pt_dev)
		return -ENOMEM;

	pt_dev->rpdev = rpdev;

	mutex_init(&pt_dev->lock);
	spin_lock_init(&pt_dev->state_lock);
	init_waitqueue_head(&pt_dev->readq);
	INIT_KFIFO(pt_dev->fifo);

	dev_set_drvdata(&rpdev->dev, pt_dev);

	cdev_init(&pt_dev->cdev, &pantilt_fops);
	pt_dev->cdev.owner = THIS_MODULE;

	ret = cdev_add(&pt_dev->cdev, pantilt_devt, 1);
	if (ret) {
		dev_err(&rpdev->dev, "cdev_add failed: %d\n", ret);
		goto err_free;
	}

	node = device_create(pantilt_class, &rpdev->dev, pantilt_devt, pt_dev, PANTILT_MOUNT);
	if (IS_ERR(node)) {
		ret = PTR_ERR(node);
		dev_err(&rpdev->dev, "device_create failed: %d\n", ret);
		goto err_cdev;
	}

	/* Last: telemetry can arrive as soon as this is sent. */
	ret = rpmsg_send(rpdev->ept, &probe_cmd, sizeof(probe_cmd));
	if (ret) {
		dev_err(&rpdev->dev, "failed to send PROBE: %d\n", ret);
		goto err_device;
	}

	dev_info(&rpdev->dev, "channel up: src=0x%x dst=0x%x\n", rpdev->src, rpdev->dst);
	return 0;

err_device:
	device_destroy(pantilt_class, pantilt_devt);
err_cdev:
	cdev_del(&pt_dev->cdev);
err_free:
	dev_set_drvdata(&rpdev->dev, NULL);
	kfree(pt_dev);
	return ret;
}

static void pantilt_rpmsg_remove(struct rpmsg_device *rpdev)
{
	struct pantilt_dev *dev = dev_get_drvdata(&rpdev->dev);

	device_destroy(pantilt_class, pantilt_devt);
	cdev_del(&dev->cdev);
	dev_set_drvdata(&rpdev->dev, NULL);
	kfree(dev);
	dev_info(&rpdev->dev, "channel down\n");
}

static const struct rpmsg_device_id pantilt_rpmsg_ids[] = {
	{ .name = "pantilt-mount" },     /* must match the M7's rpmsg_ns_announce */
	{ },
};

MODULE_DEVICE_TABLE(rpmsg, pantilt_rpmsg_ids);

static struct rpmsg_driver pantilt_rpmsg_driver = {
	.drv.name = KBUILD_MODNAME,
	.id_table = pantilt_rpmsg_ids,
	.probe    = pantilt_rpmsg_probe,
	.remove   = pantilt_rpmsg_remove,
	.callback = pantilt_rpmsg_cb,
};

static int __init pantilt_init(void)
{
	int ret;

	ret = alloc_chrdev_region(&pantilt_devt, 0, 1, PANTILT_MOUNT);
	if (ret < 0) {
		pr_err(PANTILT_MOUNT ": alloc_chrdev_region failed: %d\n", ret);
		return ret;
	}

	pantilt_class = class_create(PANTILT_MOUNT);
	if (IS_ERR(pantilt_class)) {
		ret = PTR_ERR(pantilt_class);
		pr_err(PANTILT_MOUNT ": class_create failed: %d\n", ret);
		goto err_region;
	}

	/* Last: probe() can run before this returns. */
	ret = register_rpmsg_driver(&pantilt_rpmsg_driver);
	if (ret) {
		pr_err(PANTILT_MOUNT ": register_rpmsg_driver failed: %d\n", ret);
		goto err_class;
	}

	return 0;

err_class:
	class_destroy(pantilt_class);
err_region:
	unregister_chrdev_region(pantilt_devt, 1);
	return ret;
}

static void __exit pantilt_exit(void)
{
	unregister_rpmsg_driver(&pantilt_rpmsg_driver);	/* calls remove() */
	class_destroy(pantilt_class);
	unregister_chrdev_region(pantilt_devt, 1);
}

module_init(pantilt_init);
module_exit(pantilt_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Ime Asamudo");
MODULE_DESCRIPTION("Pan-tilt mount driver");
