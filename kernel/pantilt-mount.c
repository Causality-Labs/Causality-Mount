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
#include "pantilt-mount-ioctl.h"
#include "pantilt_message.h"


#define PANTILT_MOUNT "pantilt-mount"
#define PANTILT_BUF_SIZE 256

struct pantilt_dev {
	struct rpmsg_device *rpdev;
	struct cdev cdev;
	struct mutex lock;
	struct pantilt_pos pos;
	struct pantilt_speed speed;
	bool enabled;
	wait_queue_head_t readq;
	wait_queue_head_t writeq;
	DECLARE_KFIFO(fifo, char, PANTILT_BUF_SIZE);
};

static dev_t pantilt_devt;
static struct class *pantilt_class;


static int pantilt_open(struct inode *inode, struct file *filp)
{
	struct pantilt_dev *dev = container_of(inode->i_cdev, struct pantilt_dev, cdev);

	filp->private_data = dev;
	pr_info(PANTILT_MOUNT ": open\n");
	return 0;
}

static int pantilt_release(struct inode *inode, struct file *filp)
{
	pr_info(PANTILT_MOUNT ": release\n");
	return 0;
}

static long pantilt_unlocked_ioctl(struct file *filp, unsigned int cmd, unsigned long arg)
{
	struct pantilt_dev *dev = filp->private_data;
	void __user *uarg = (void __user *)arg;
	struct pantilt_pos pos;
	struct pantilt_speed speed;
	long ret = 0;

	if (mutex_lock_interruptible(&dev->lock))
		return -ERESTARTSYS;

	switch (cmd) {
	case PANTILT_SET_POS:
		if (copy_from_user(&pos, uarg, sizeof(pos)))
			ret = -EFAULT;
		else
			dev->pos = pos;
		break;

	case PANTILT_GET_STATE:
		if (copy_to_user(uarg, &dev->pos, sizeof(dev->pos)))
			ret = -EFAULT;
		break;

	case PANTILT_ENABLE:
		dev->enabled = true;
		pr_info(PANTILT_MOUNT ": enabled\n");
		break;

	case PANTILT_DISABLE:
		dev->enabled = false;
		pr_info(PANTILT_MOUNT ": disabled\n");
		break;

	case PANTILT_HOME:
		dev->pos.pan_cdeg = 0;
		dev->pos.tilt_cdeg = 0;
		pr_info(PANTILT_MOUNT ": homed\n");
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

		dev->speed = speed;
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
	unsigned int bytes_read = 0;
	int ret;

	if (mutex_lock_interruptible(&dev->lock))
		return -ERESTARTSYS;

	// Only enter this while loop, if there is no data in the fifo
	while (kfifo_is_empty(&dev->fifo)) {
		/* Release the lock so a writer can get in and add data. */
		mutex_unlock(&dev->lock);

		/* Caller asked not to wait: tell them to try again later. */
		if (filp->f_flags & O_NONBLOCK)
			return -EAGAIN;

		/* Sleep until a writer adds data. Ctrl+C wakes us and aborts. */
		if (wait_event_interruptible(dev->readq, !kfifo_is_empty(&dev->fifo)))
			return -ERESTARTSYS;

		/* Woken up: take the lock again, then loop to re-check the fifo. */
		if (mutex_lock_interruptible(&dev->lock))
			return -ERESTARTSYS;
	}

	ret = kfifo_to_user(&dev->fifo, buf, count, &bytes_read);

	mutex_unlock(&dev->lock);

	if (ret)
		return -EFAULT;

	wake_up_interruptible(&dev->writeq);

	pr_info(PANTILT_MOUNT ": read %u bytes\n", bytes_read);
	return bytes_read;
}

static ssize_t pantilt_write(struct file *filp, const char __user *buf, size_t count, loff_t *ppos)
{
	struct pantilt_dev *dev = filp->private_data;
	unsigned int bytes_written = 0;
	int ret;

	if (mutex_lock_interruptible(&dev->lock))
		return -ERESTARTSYS;

	while (kfifo_is_full(&dev->fifo)) {
		/* Release the lock so a reader can get in and make space. */
		mutex_unlock(&dev->lock);

		/* Caller asked not to wait: tell them to try again later. */
		if (filp->f_flags & O_NONBLOCK)
			return -EAGAIN;

		/* Sleep until a reader makes space. Ctrl+C wakes us and aborts. */
		if (wait_event_interruptible(dev->writeq, !kfifo_is_full(&dev->fifo)))
			return -ERESTARTSYS;

		/* Woken up: take the lock again, then loop to re-check the fifo. */
		if (mutex_lock_interruptible(&dev->lock))
			return -ERESTARTSYS;
	}

	ret = kfifo_from_user(&dev->fifo, buf, count, &bytes_written);

	mutex_unlock(&dev->lock);

	if (ret)
		return -EFAULT;

	wake_up_interruptible(&dev->readq);

	pr_info(PANTILT_MOUNT ": wrote %u bytes\n", bytes_written);
	return bytes_written;
}

static __poll_t pantilt_poll(struct file *filp, struct poll_table_struct *wait)
{
	struct pantilt_dev *dev = filp->private_data;
	__poll_t mask = 0;

	// Notify poll when data arrives
	poll_wait(filp, &dev->readq, wait);

	// Notify poll when space frees up
	poll_wait(filp, &dev->writeq, wait);

	if (!kfifo_is_empty(&dev->fifo))
		mask |= EPOLLIN | EPOLLRDNORM;

	if (!kfifo_is_full(&dev->fifo))
		mask |= EPOLLOUT | EPOLLWRNORM;

	return mask;
}

static int pantilt_rpmsg_cb(struct rpmsg_device *rpdev, void *data, int len,
			    void *priv, u32 src)
{
	dev_info(&rpdev->dev, "rx %d bytes from 0x%x\n", len, src);
	print_hex_dump(KERN_INFO, "rx: ", DUMP_PREFIX_OFFSET, 16, 1, data, len, false);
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
	.write = pantilt_write,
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
	init_waitqueue_head(&pt_dev->readq);
	init_waitqueue_head(&pt_dev->writeq);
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
