#include <linux/string.h>
#include <asm/uaccess.h>


#include <linux/module.h>
#include <linux/proc_fs.h>

#include <linux/miscdevice.h>


static u16 tp_ver_show = 0;
static char tp_ver_show_str[80] = {0x00};
static char module_name[80] = {0x00};

static int tp_version_open(struct inode *inode, struct file *file)
{
    return 0;
}

static int tp_version_release(struct inode *inode, struct file *file)
{
    return 0;
}

static ssize_t tp_version_read(struct file *file, char __user *buf, size_t count, loff_t *pos)
{
    char tp_version[60] = {0}; //liyong2 2014.1.9

    if((0 == tp_ver_show) && (0 == strlen(tp_ver_show_str)))
        strcpy(tp_version,"no tp");
    else if (0 < tp_ver_show)
        snprintf(tp_version, 60,"%s V%x\n", module_name, tp_ver_show);  //liyong2 2014.1.4
    else if (0 < strlen(tp_ver_show_str))
        snprintf(tp_version, 60,"%s\n%s\n", module_name, tp_ver_show_str);  //liyong2 2014.1.4

    if(copy_to_user(buf, tp_version, strlen(tp_version)))
        return -EFAULT;

    return strlen(tp_version);
}

static struct file_operations tp_version_fops = {
    .owner = THIS_MODULE,
    .open = tp_version_open,
    .release = tp_version_release,
    .read = tp_version_read,
};

static struct miscdevice tp_version_device = {
    .minor = MISC_DYNAMIC_MINOR,
    .name = "tp_version",
    .fops = &tp_version_fops,
};

static int  gtp_proc_tp_info_read(char *page, char **start, off_t off,
                                    int count, int *eof, void *data)
{
    int cnt=0;
    if(off != 0)
        return 0;

    if((0 == tp_ver_show) && (0 == strlen(tp_ver_show_str)))
        cnt = sprintf(page, "no tp\n");
    else if (0 < tp_ver_show)
        cnt = sprintf(page, "0x%x\n", tp_ver_show);
    else if (0 < strlen(tp_ver_show_str))
        cnt = sprintf(page, "0x%s\n", tp_ver_show_str);

    *eof = 1;
    return cnt;
}

static int tp_fm_creat_proc_entry(void)
{
    struct proc_dir_entry *proc_entry_tp;

    proc_entry_tp = create_proc_entry("tp_info", 0444, NULL);
    if (proc_entry_tp) {
        proc_entry_tp->read_proc = gtp_proc_tp_info_read;
        proc_entry_tp->write_proc = NULL;
    }
    else {
        pr_err("add /proc/tp_info error \n");
    }

    return 0;
}

int init_tp_fm_info(u16 version_info_num, char* version_info_str, char *name)
{
    tp_ver_show = version_info_num;

    if (NULL != version_info_str)
        strcpy(tp_ver_show_str, version_info_str);
    if (NULL != name)
        strcpy(module_name, name);

    misc_register(&tp_version_device);
    tp_fm_creat_proc_entry();

    return 0;
}

int deinit_tp_fm_info(void)
{
    misc_deregister(&tp_version_device);
    return 0;
}

MODULE_DESCRIPTION("GTP Series Driver");
MODULE_LICENSE("GPL");
