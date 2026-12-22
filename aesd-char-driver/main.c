/**
 * @file aesdchar.c
 * @brief Functions and data related to the AESD char driver implementation
 *
 * Based on the implementation of the "scull" device driver, found in
 * Linux Device Drivers example code.
 *
 * @author Dan Walkes
 * @date 2019-10-22
 * @copyright Copyright (c) 2019
 *
 */

#include <linux/module.h>
#include <linux/init.h>
#include <linux/slab.h>
#include <linux/printk.h>
#include <linux/types.h>
#include <linux/cdev.h>
#include <linux/fs.h> // file_operations
#include <linux/errno.h>
#include "aesdchar.h"
#include "aesd_ioctl.h"

int aesd_major =   0; // use dynamic major
int aesd_minor =   0;

MODULE_AUTHOR("Yassine Ouled Ahmed"); /** TODO: fill in your name **/
MODULE_LICENSE("Dual BSD/GPL");

struct aesd_dev aesd_device;

int aesd_open(struct inode *inode, struct file *filp);
int aesd_release(struct inode *inode, struct file *filp);
ssize_t aesd_read(struct file *filp, char __user *buf, size_t count, loff_t *f_pos);
ssize_t aesd_write(struct file *filp, const char __user *buf, size_t count, loff_t *f_pos);
static int aesd_setup_cdev(struct aesd_dev *dev);
int aesd_init_module(void);
void aesd_cleanup_module(void);

int aesd_open(struct inode *inode, struct file *filp)
{
    PDEBUG("open");
    /**
     * TODO: handle open
     */
    struct aesd_dev* dev;
    dev = container_of(inode->i_cdev, struct aesd_dev, cdev);
    filp->private_data = dev;

    return 0;
}

int aesd_release(struct inode *inode, struct file *filp)
{
    PDEBUG("release");
    /**
     * TODO: handle release
     */
    filp->private_data = NULL;
    return 0;
}

ssize_t aesd_read(struct file *filp, char __user *buf, size_t count,
                loff_t *f_pos)
{
    ssize_t retval;
    size_t entry_offset_byte_rtn;
    size_t bytes_available;
    size_t bytes_to_copy;
    size_t remaining;
    size_t total_bytes = 0;
    unsigned long uncopied;
    struct aesd_buffer_entry * entry;
    struct aesd_dev *dev;

    PDEBUG("read %zu bytes with offset %lld",count,*f_pos);
    /**
     * TODO: handle read
     */
    if(!filp || !buf || !f_pos || *f_pos < 0){
        return -EINVAL;
    }
    
    if(!filp->private_data){
        return -EFAULT;
    }
 
    if(count == 0){
        return 0;
    }

    dev = filp->private_data;

    if (mutex_lock_interruptible(&dev->lock)){
        return -ERESTARTSYS;
    }
    
    while(total_bytes < count){
        entry = aesd_circular_buffer_find_entry_offset_for_fpos(&dev->buffer,(size_t)*f_pos, &entry_offset_byte_rtn);
        PDEBUG("Entry: %lu, entry_offset_byte_rtn: %lu", entry, entry_offset_byte_rtn); 
        if(!entry){
            break;
        }

        if(entry_offset_byte_rtn >= entry->size){
            retval = -EIO;
            goto out_unlock;
        }
        
        bytes_available = entry->size - entry_offset_byte_rtn;
        remaining = count - total_bytes;
        bytes_to_copy = (remaining < bytes_available) ? remaining : bytes_available;
        PDEBUG("count: %ld, bytes_available: %ld, remaining: %ld, total_bytes: %ld", count, bytes_available, remaining, total_bytes); 
        uncopied = copy_to_user(buf, entry->buffptr + entry_offset_byte_rtn, bytes_to_copy);
        if(uncopied != 0){
            retval = -EFAULT;
            goto out_unlock;
        }

        buf += bytes_to_copy;
        *f_pos += bytes_to_copy;
        total_bytes += bytes_to_copy;
    }
    
    retval =  (ssize_t)total_bytes;
   
out_unlock:
    mutex_unlock(&dev->lock);
         
    return retval;
}

ssize_t aesd_write(struct file *filp, const char __user *buf, size_t count,
                loff_t *f_pos)
{
    ssize_t retval;
    char *new_buf;
    size_t new_size;
    unsigned long uncopied;
    struct aesd_dev *dev;

    PDEBUG("write %zu bytes with offset %lld",count,*f_pos);
    /**
     * TODO: handle write
     */
    
    if(!filp || !buf || !f_pos){
        return -EINVAL;
    }

    if(!filp->private_data){
        return -EFAULT;
    }

    if(count == 0){
        return 0;
    }
    
    dev = filp->private_data;

    if (mutex_lock_interruptible(&dev->lock)){
        return -ERESTARTSYS;
    }

    new_size = dev->entry.size + count;

    if(dev->entry.buffptr == NULL){
        new_buf = kmalloc(new_size * sizeof(char), GFP_KERNEL);
    }else{
        new_buf = krealloc(dev->entry.buffptr, new_size * sizeof(char), GFP_KERNEL);
    }

    if(new_buf == NULL){
        retval = -ENOMEM;
        goto out_unlock;
    }
    
    dev->entry.buffptr = new_buf;

    uncopied = copy_from_user((void *)(dev->entry.buffptr + dev->entry.size), buf, count);
    if(uncopied != 0){
        retval = -EFAULT;
        goto out_unlock;
    }

    dev->entry.size = new_size;

    if(dev->entry.buffptr[dev->entry.size - 1] == '\n'){
        PDEBUG("New emtry inserted into circular buffer");
        if (dev->buffer.full && dev->buffer.entry[dev->buffer.in_offs].buffptr) {
            kfree(dev->buffer.entry[dev->buffer.in_offs].buffptr);
            dev->buffer.entry[dev->buffer.in_offs].buffptr = NULL;
            dev->buffer.entry[dev->buffer.in_offs].size = 0;

        }
        aesd_circular_buffer_add_entry(&dev->buffer, &dev->entry);
        dev->entry.buffptr = NULL;
        dev->entry.size = 0;
    }
    
    retval = count;

out_unlock:
    mutex_unlock(&dev->lock);

    return retval;
}

static size_t aesd_circular_buffer_total_size(struct aesd_circular_buffer *buffer)
{
    uint8_t index;
    struct aesd_buffer_entry *entry;
    size_t total = 0;

    AESD_CIRCULAR_BUFFER_FOREACH(entry, buffer, index) {
        total += entry->size;
    }

    return total;
}

loff_t aesd_llseek(struct file *filp, loff_t off, int whence)
{
    struct aesd_dev *dev;
    loff_t total_size;
    loff_t newpos;

    if (!filp || !filp->private_data) {
        return -EINVAL;
    }

    dev = filp->private_data;

    if (mutex_lock_interruptible(&dev->lock)) {
        return -ERESTARTSYS;
    }

    total_size = (loff_t)aesd_circular_buffer_total_size(&dev->buffer);

    switch (whence) {
    case SEEK_SET:
        newpos = off;
        break;
    case SEEK_CUR:
        newpos = filp->f_pos + off;
        break;
    case SEEK_END:
        newpos = total_size + off;
        break;
    default:
        mutex_unlock(&dev->lock);
        return -EINVAL;
    }

    if (newpos < 0 || newpos > total_size) {
        mutex_unlock(&dev->lock);
        return -EINVAL;
    }

    filp->f_pos = newpos;
    mutex_unlock(&dev->lock);
    return newpos;
}

static size_t aesd_circular_buffer_entry_count(struct aesd_circular_buffer *buffer)
{
    size_t max_entries = AESDCHAR_MAX_WRITE_OPERATIONS_SUPPORTED;

    if (buffer->full) {
        return max_entries;
    }
    if (buffer->in_offs >= buffer->out_offs) {
        return buffer->in_offs - buffer->out_offs;
    }
    return max_entries - buffer->out_offs + buffer->in_offs;
}

static long aesd_adjust_file_offset(struct file *filp,
                                    unsigned int write_cmd,
                                    unsigned int write_cmd_offset)
{
    struct aesd_dev *dev = filp->private_data;
    size_t entry_count;
    size_t max_entries = AESDCHAR_MAX_WRITE_OPERATIONS_SUPPORTED;
    size_t cmd_idx;
    size_t i;
    loff_t new_pos = 0;
    long retval = 0;

    if (mutex_lock_interruptible(&dev->lock)) {
        return -ERESTARTSYS;
    }

    entry_count = aesd_circular_buffer_entry_count(&dev->buffer);
    if (write_cmd >= entry_count) {
        retval = -EINVAL;
        goto out_unlock;
    }

    cmd_idx = (dev->buffer.out_offs + write_cmd) % max_entries;
    if (write_cmd_offset >= dev->buffer.entry[cmd_idx].size) {
        retval = -EINVAL;
        goto out_unlock;
    }

    for (i = 0; i < write_cmd; i++) {
        size_t idx = (dev->buffer.out_offs + i) % max_entries;
        new_pos += (loff_t)dev->buffer.entry[idx].size;
    }
    new_pos += (loff_t)write_cmd_offset;

    filp->f_pos = new_pos;

out_unlock:
    mutex_unlock(&dev->lock);
    return retval;
}

long aesd_ioctl(struct file *filp, unsigned int cmd, unsigned long arg)
{
    struct aesd_seekto seekto;

    if (!filp || !filp->private_data) {
        return -EINVAL;
    }

    switch (cmd) {
    case AESDCHAR_IOCSEEKTO:
        if (copy_from_user(&seekto, (const struct aesd_seekto __user *)arg, sizeof(seekto))) {
            return -EFAULT;
        }
        return aesd_adjust_file_offset(filp, seekto.write_cmd, seekto.write_cmd_offset);
    default:
        return -ENOTTY;
    }
}

struct file_operations aesd_fops = {
    .owner = THIS_MODULE,
    .llseek = aesd_llseek,
    .read = aesd_read,
    .write = aesd_write,
    .unlocked_ioctl = aesd_ioctl,
    .open = aesd_open,
    .release = aesd_release,
};

static int aesd_setup_cdev(struct aesd_dev *dev)
{
    int err, devno = MKDEV(aesd_major, aesd_minor);

    cdev_init(&dev->cdev, &aesd_fops);
    dev->cdev.owner = THIS_MODULE;
    dev->cdev.ops = &aesd_fops;
    err = cdev_add (&dev->cdev, devno, 1);
    if (err) {
        printk(KERN_ERR "Error %d adding aesd cdev", err);
    }
    return err;
}

int aesd_init_module(void)
{
    dev_t dev = 0;
    int result;
    result = alloc_chrdev_region(&dev, aesd_minor, 1,
            "aesdchar");
    aesd_major = MAJOR(dev);
    if (result < 0) {
        printk(KERN_WARNING "Can't get major %d\n", aesd_major);
        return result;
    }
    memset(&aesd_device,0,sizeof(struct aesd_dev));

    /**
     * TODO: initialize the AESD specific portion of the device
     */
    aesd_circular_buffer_init(&aesd_device.buffer);
    mutex_init(&aesd_device.lock);
    result = aesd_setup_cdev(&aesd_device);
    if( result ) {
        unregister_chrdev_region(dev, 1);
    }

    return result;
}

void aesd_cleanup_module(void)
{
    uint8_t index;
    struct aesd_buffer_entry *entry;
    struct aesd_dev *dev = &aesd_device;
    dev_t devno = MKDEV(aesd_major, aesd_minor);

    cdev_del(&dev->cdev);

    /**
     * TODO: cleanup AESD specific poritions here as necessary
     */
    mutex_lock(&dev->lock);

    if(dev->entry.buffptr){
        kfree(dev->entry.buffptr);        
        dev->entry.buffptr = NULL;
        dev->entry.size = 0;
    }

    AESD_CIRCULAR_BUFFER_FOREACH(entry,&dev->buffer,index) {
        kfree(entry->buffptr);
        entry->buffptr = NULL;
        entry->size = 0;
    }
    
    mutex_unlock(&dev->lock); 
    
    unregister_chrdev_region(devno, 1);
}

module_init(aesd_init_module);
module_exit(aesd_cleanup_module);
