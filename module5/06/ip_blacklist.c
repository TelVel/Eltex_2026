#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/netfilter.h>
#include <linux/netfilter_ipv4.h>
#include <linux/ip.h>
#include <linux/proc_fs.h>
#include <linux/uaccess.h>
#include <linux/list.h>
#include <linux/slab.h>
#include <linux/inet.h>

MODULE_LICENSE("GPL");
MODULE_AUTHOR("OblaukhovPK");
MODULE_DESCRIPTION("Netfilter module: block outgoing packets to blacklisted IPs via /proc");

struct blacklist_entry {
    __be32 ip;
    struct list_head list;
};

static LIST_HEAD(blacklist);
static DEFINE_SPINLOCK(blacklist_lock);
static struct proc_dir_entry *proc_entry;
static struct nf_hook_ops nfho;

static bool is_blacklisted(__be32 ip)
{
    struct blacklist_entry *entry;

    spin_lock(&blacklist_lock);
    list_for_each_entry(entry, &blacklist, list) {
        if (entry->ip == ip) {
            spin_unlock(&blacklist_lock);
            return true;
        }
    }
    spin_unlock(&blacklist_lock);
    return false;
}

static unsigned int hook_func_out(void *priv,
                                  struct sk_buff *skb,
                                  const struct nf_hook_state *state)
{
    struct iphdr *iph = ip_hdr(skb);

    if (iph && is_blacklisted(iph->daddr)) {
        pr_info("Chrdev: DROP outgoing packet to %pI4\n", &iph->daddr);
        return NF_DROP;
    }
    return NF_ACCEPT;
}

static ssize_t proc_read(struct file *file, char __user *buf,
                         size_t count, loff_t *ppos)
{
    struct blacklist_entry *entry;
    char *kbuf;
    int len = 0;

    if (*ppos > 0)
        return 0;

    kbuf = kzalloc(4096, GFP_KERNEL);
    if (!kbuf)
        return -ENOMEM;

    spin_lock(&blacklist_lock);
    list_for_each_entry(entry, &blacklist, list)
        len += scnprintf(kbuf + len, 4096 - len, "%pI4\n", &entry->ip);
    spin_unlock(&blacklist_lock);

    if (copy_to_user(buf, kbuf, len))
        len = -EFAULT;
    else
        *ppos += len;

    kfree(kbuf);
    return len;
}

static ssize_t proc_write(struct file *file, const char __user *buf,
                          size_t count, loff_t *ppos)
{
    char kbuf[128];
    char *cmd, *ip_str;
    __be32 ip;
    struct blacklist_entry *entry, *tmp;

    if (count > sizeof(kbuf) - 1)
        return -EINVAL;

    if (copy_from_user(kbuf, buf, count))
        return -EFAULT;
    kbuf[count] = '\0';

    cmd = strim(kbuf);
    ip_str = strchr(cmd, ' ');
    if (!ip_str)
        return -EINVAL;
    *ip_str++ = '\0';
    ip_str = strim(ip_str);

    if (!in4_pton(ip_str, -1, (u8 *)&ip, '\0', NULL))
        return -EINVAL;

    if (strcmp(cmd, "add") == 0) {
        if (!is_blacklisted(ip)) {
            entry = kmalloc(sizeof(*entry), GFP_KERNEL);
            if (!entry)
                return -ENOMEM;
            entry->ip = ip;
            spin_lock(&blacklist_lock);
            list_add_tail(&entry->list, &blacklist);
            spin_unlock(&blacklist_lock);
            pr_info("Chrdev: added %pI4\n", &ip);
        }
    } else if (strcmp(cmd, "del") == 0) {
        spin_lock(&blacklist_lock);
        list_for_each_entry_safe(entry, tmp, &blacklist, list) {
            if (entry->ip == ip) {
                list_del(&entry->list);
                kfree(entry);
                break;
            }
        }
        spin_unlock(&blacklist_lock);
        pr_info("Chrdev: removed %pI4\n", &ip);
    } else {
        return -EINVAL;
    }

    return count;
}

static const struct proc_ops proc_fops = {
    .proc_read  = proc_read,
    .proc_write = proc_write,
};

static int __init Chrdev_init(void)
{
    nfho.hook     = hook_func_out;
    nfho.hooknum  = NF_INET_LOCAL_OUT;
    nfho.pf       = PF_INET;
    nfho.priority = NF_IP_PRI_FIRST;

    if (nf_register_net_hook(&init_net, &nfho))
        return -1;

    proc_entry = proc_create("ip_blacklist", 0666, NULL, &proc_fops);
    if (!proc_entry) {
        nf_unregister_net_hook(&init_net, &nfho);
        return -ENOMEM;
    }

    pr_info("Chrdev: module loaded\n");
    return 0;
}

static void __exit Chrdev_exit(void)
{
    struct blacklist_entry *entry, *tmp;

    proc_remove(proc_entry);
    nf_unregister_net_hook(&init_net, &nfho);

    spin_lock(&blacklist_lock);
    list_for_each_entry_safe(entry, tmp, &blacklist, list) {
        list_del(&entry->list);
        kfree(entry);
    }
    spin_unlock(&blacklist_lock);

    pr_info("Chrdev: module unloaded\n");
}

module_init(Chrdev_init);
module_exit(Chrdev_exit);