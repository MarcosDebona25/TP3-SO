#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <errno.h>
#include <stdbool.h>

#define SUPERBLOCK_OFFSET 1024
#define SUPERBLOCK_SIZE   1024
#define EXT2_SUPER_MAGIC  0xEF53

struct ext2_super_block_local {
    uint32_t s_inodes_count;
    uint32_t s_blocks_count;
    uint32_t s_r_blocks_count;
    uint32_t s_free_blocks_count;
    uint32_t s_free_inodes_count;
    uint32_t s_first_data_block;
    uint32_t s_log_block_size;
    uint32_t s_log_frag_size;
    uint32_t s_blocks_per_group;
    uint32_t s_frags_per_group;
    uint32_t s_inodes_per_group;
    uint32_t s_mtime;
    uint32_t s_wtime;
    uint16_t s_mnt_count;
    uint16_t s_max_mnt_count;
    uint16_t s_magic;
    uint16_t s_state;
    uint16_t s_errors;
    uint16_t s_minor_rev_level;
    uint32_t s_lastcheck;
    uint32_t s_checkinterval;
    uint32_t s_creator_os;
    uint32_t s_rev_level;
    uint16_t s_def_resuid;
    uint16_t s_def_resgid;
    uint32_t s_first_ino;
    uint16_t s_inode_size;
} __attribute__((packed));


struct ext2_group_desc_local {
    uint32_t bg_block_bitmap;      
    uint32_t bg_inode_bitmap;      
    uint32_t bg_inode_table;       
    uint16_t bg_free_blocks_count; 
    uint16_t bg_free_inodes_count; 
    uint16_t bg_used_dirs_count;   
    uint16_t bg_pad;              
    uint32_t bg_reserved[3];       
} __attribute__((packed));

struct ext2_inode_local {
    uint16_t i_mode;        
    uint16_t i_uid;         
    uint32_t i_size;       
    uint32_t i_atime;      
    uint32_t i_ctime;       
    uint32_t i_mtime;      
    uint32_t i_dtime;       
    uint16_t i_gid;         
    uint16_t i_links_count; 
    uint32_t i_blocks;      
    uint32_t i_flags;       
    uint32_t i_osd1;        
    uint32_t i_block[15];   
    uint32_t i_generation; 
    uint32_t i_file_acl;    
    uint32_t i_dir_acl;     
    uint32_t i_faddr;      
    uint8_t  extra[3];
} __attribute__((packed));

struct ext2_dir_entry_local {
    uint32_t inode;
    uint16_t rec_len;
    uint8_t  name_len;
    uint8_t  file_type;
    char     name[];
} __attribute__((packed));

void mostrar_uso(const char *prog) {
    printf("Modo de uso:\n");
    printf("    %s -s fs.img\n", prog);
    printf("    %s -g fs.img\n", prog);
    printf("    %s -i nro_inodo fs.img\n", prog);
    printf("    %s -r fs.img\n", prog);
}

void epoch_convertir(uint32_t epoch, char *buff, size_t bufflen) {
    if (bufflen == 0) return;

    if (epoch == 0) {
        snprintf(buff, bufflen, "1970-01-01 00:00:00");
        return;
    }

    time_t t = (time_t)epoch;
    struct tm tm;
    if (gmtime_r(&t, &tm) == NULL) {
        snprintf(buff, bufflen, "0000-00-00 00:00:00");
        return;
    }

    if (strftime(buff, bufflen, "%Y-%m-%d %H:%M:%S", &tm) == 0) {
        if (bufflen > 0) buff[0] = '\0';
    }
}

void contar_bits_en_mapa(unsigned char *mapa, uint32_t total_items, uint32_t *ocupados, uint32_t *libres) {
    *ocupados = 0;
    *libres = 0;
    uint32_t i;
    for (i = 0; i < total_items; i++) {
        int byte_idx = i / 8;
        int bit_idx = i % 8;
        
        if ((mapa[byte_idx] >> bit_idx) & 1) {
            (*ocupados)++;
        } else {
            (*libres)++;
        }
    }
}

static int leer_inodo(int fd, struct ext2_super_block_local *sb, struct ext2_group_desc_local *gd, uint32_t nro_inodo, struct ext2_inode_local *out) {
    uint32_t block_size = 1024 << sb->s_log_block_size;
    uint32_t inode_size = 128;
    off_t off;

    off = (off_t)gd->bg_inode_table * block_size;
    off += (nro_inodo - 1) * inode_size;

    if (lseek(fd, off, SEEK_SET) < 0) return -1;
    if (read(fd, out, sizeof(*out)) != sizeof(*out)) return -1;
    return 0;
}

static void recorrer_bloques_directos(int fd, struct ext2_super_block_local *sb, struct ext2_group_desc_local *gd, struct ext2_inode_local *inode_root) {
    uint32_t block_size = 1024 << sb->s_log_block_size;
    int idx;

    printf("== Directorio raíz (inodo 2) ==\n");
    printf("INO      TIPO       LINKS TAM      PERMISOS   FECHA MODIF          NOMBRE\n");

    for (idx = 0; idx < 12; idx++) {
        uint32_t b = inode_root->i_block[idx];
        off_t offset_bloque;
        uint32_t leido;

        if (b == 0)
            continue;

        offset_bloque = (off_t)b * block_size;
        leido = 0;

        while (leido < block_size) {
            struct ext2_dir_entry_local header;
            struct ext2_dir_entry_local *de;
            char nombre[256];
            struct ext2_inode_local in;
            char *tipo;
            char perm[11];
            char tabla_perms[9] = {'r','w','x','r','w','x','r','w','x'};
            int p;
            char f_mod[64];

            if (lseek(fd, offset_bloque + leido, SEEK_SET) < 0) break;
            if (read(fd, &header, 8) != 8) break;

            if (header.rec_len < 8) break;
            if (header.inode == 0) {
                leido += header.rec_len;
                continue;
            }

            {
                uint16_t resto = header.rec_len - 8;
                uint8_t buffer[4096];

                memcpy(buffer, &header, 8);  
                if (resto > 0) {
                    if (lseek(fd, offset_bloque + leido + 8, SEEK_SET) < 0) break;
                    if (read(fd, buffer + 8, resto) != resto) break;
                }

                de = (struct ext2_dir_entry_local *)buffer;
            }

            if (de->name_len > 255) break;
            memcpy(nombre, de->name, de->name_len);
            nombre[de->name_len] = 0;

            if (leer_inodo(fd, sb, gd, de->inode, &in) < 0)
                break;

            tipo = "file";
            if ((in.i_mode & 0xF000) == 0x4000) tipo = "dir";
            else if ((in.i_mode & 0xF000) == 0xA000) tipo = "link";

            perm[0] = (tipo == (char*)"dir") ? 'd' :
                    (tipo == (char*)"link") ? 'l' : '-';

            for (p = 0; p < 9; p++) {
                if (in.i_mode & (1 << (8 - p))) perm[p+1] = tabla_perms[p];
                else perm[p+1] = '-';
            }
            perm[10] = 0;
            epoch_convertir(in.i_mtime, f_mod, sizeof(f_mod));

            printf("%-8u %-10s %-5u %-8u %-10s %-20s %s\n", de->inode, tipo, in.i_links_count, in.i_size, perm, f_mod, nombre);

            leido += header.rec_len;
        }
    }
}

void imprimir_info_grupo(void) {
    printf("\t============= GRUPO 30 =============\n");
    printf("Debona, Marcos Joel - marcosjd2005@gmail.com\n");
    printf("Gaitan, Gonzalo Andres - gonzagaitan8@gmail.com\n");
    printf("Solari, Bartolome Ernesto - solaribarto@gmail.com\n");
    printf("\t====================================\n");
}

int ejercicio1(const char *ruta_imagen) {
    int fd = open(ruta_imagen, O_RDONLY);
    if (fd < 0) {
        fprintf(stderr, "Error: no se pudo abrir \"%s\": %s\n", ruta_imagen, strerror(errno));
        return -1;
    }

    if (lseek(fd, SUPERBLOCK_OFFSET, SEEK_SET) == (off_t)-1) {
        fprintf(stderr, "Error: lseek superbloque: %s\n", strerror(errno));
        close(fd);
        return -1;
    }

    struct ext2_super_block_local sb;
    ssize_t leidos = read(fd, &sb, sizeof(sb));
    if (leidos < (ssize_t)sizeof(sb)) {
        fprintf(stderr, "Error: lectura superbloque: bytes leidos %zd (esperados %zu)\n",
                leidos, sizeof(sb));
        close(fd);
        return -1;
    }

    if (sb.s_magic != EXT2_SUPER_MAGIC) {
        fprintf(stderr, "Error: imagen no corresponde a EXT2 (magic 0x%04x != 0x%04x)\n",
                sb.s_magic, EXT2_SUPER_MAGIC);
        close(fd);
        return -1;
    }

    uint32_t tam_bloque = 1024u << sb.s_log_block_size;
    uint32_t tam_direccion = 4;
    uint64_t punteros_por_bloque = tam_bloque / tam_direccion;

    uint64_t p = punteros_por_bloque;
    uint64_t p2 = p * p;
    uint64_t p3 = p2 * p;
    uint64_t cant_punteros_estructura = 12 + p + p2 + p3;

    uint64_t cant_punteros_direccionamiento = (uint64_t)1 << 32;
    uint64_t nros_punteros = cant_punteros_estructura;
    if (cant_punteros_direccionamiento < cant_punteros_estructura)
        nros_punteros = cant_punteros_direccionamiento;

    uint64_t tam_max_archivo = (uint64_t)tam_bloque * nros_punteros;

    char fecha_ultimo_montaje[64];
    char fecha_ultima_escritura[64];
    char fecha_ultimo_fsck[64];

    epoch_convertir(sb.s_mtime, fecha_ultimo_montaje, sizeof(fecha_ultimo_montaje));
    epoch_convertir(sb.s_wtime, fecha_ultima_escritura, sizeof(fecha_ultima_escritura));
    epoch_convertir(sb.s_lastcheck, fecha_ultimo_fsck, sizeof(fecha_ultimo_fsck));

    printf("== Superbloque EXT2 ==\n");
    printf("Inodos totales:          %u\n", sb.s_inodes_count);
    printf("Bloques totales:         %u\n", sb.s_blocks_count);
    printf("Inodos libres:           %u\n", sb.s_free_inodes_count);
    printf("Bloques libres:          %u\n", sb.s_free_blocks_count);
    printf("Bloques reservados:      %u\n", sb.s_r_blocks_count);
    printf("Bloque de inicio datos:  %u\n", sb.s_first_data_block);
    printf("Tamaño de bloque:        %u bytes\n", tam_bloque);
    printf("Inodos por grupo:        %u\n", sb.s_inodes_per_group);
    printf("Bloques por grupo:       %u\n", sb.s_blocks_per_group);
    printf("Último montaje:          %s\n", fecha_ultimo_montaje);
    printf("Última escritura:        %s\n", fecha_ultima_escritura);
    printf("Último chequeo fsck:     %s\n", fecha_ultimo_fsck);

    double mib = (double)tam_max_archivo / (1024.0 * 1024.0);
    printf("Tamaño máximo teórico de archivo (aprox): %llu bytes (%.2f MiB)\n",
           (unsigned long long)tam_max_archivo, mib);

    close(fd);
    return 0;
}

int ejercicio2(const char *ruta_imagen) {
    int fd = open(ruta_imagen, O_RDONLY);
    if (fd < 0) {
        fprintf(stderr, "Error: no se pudo abrir \"%s\": %s\n", ruta_imagen, strerror(errno));
        return -1;
    }

    struct ext2_super_block_local sb;
    load_super:
    if (lseek(fd, SUPERBLOCK_OFFSET, SEEK_SET) == (off_t)-1) {
        perror("Error lseek superbloque");
        close(fd);
        return -1;
    }
    if (read(fd, &sb, sizeof(sb)) < (ssize_t)sizeof(sb)) {
        perror("Error lectura superbloque");
        close(fd);
        return -1;
    }
    if (sb.s_magic != EXT2_SUPER_MAGIC) {
        fprintf(stderr, "Error: No es un volumen EXT2 válido (magic mismatch).\n");
        close(fd);
        return -1;
    }

    uint32_t tam_bloque = 1024 << sb.s_log_block_size;
    off_t offset_gd = (off_t)(sb.s_first_data_block + 1) * tam_bloque;

    struct ext2_group_desc_local gd;
    if (lseek(fd, offset_gd, SEEK_SET) == (off_t)-1) {
        perror("Error lseek group descriptor");
        close(fd);
        return -1;
    }
    if (read(fd, &gd, sizeof(gd)) < (ssize_t)sizeof(gd)) {
        perror("Error lectura group descriptor");
        close(fd);
        return -1;
    }

    printf("== Descriptor de Grupo 0 ==\n");
    printf("Bloque bitmap de bloques: %u\n", gd.bg_block_bitmap);
    printf("Bloque bitmap de inodos:  %u\n", gd.bg_inode_bitmap);
    printf("Bloque tabla de inodos:   %u\n", gd.bg_inode_table);
    printf("Bloques libres (sb):   %u\n", gd.bg_free_blocks_count);
    printf("Inodos libres (sb):    %u\n", gd.bg_free_inodes_count);
    printf("Directorios en grupo:     %u\n", gd.bg_used_dirs_count);


    close(fd);
    return 0;
}

int ejercicio3(const char *ruta_imagen, int nro_inodo) {
    int fd = open(ruta_imagen, O_RDONLY);
    if (fd < 0) {
        fprintf(stderr, "Error: no se pudo abrir \"%s\": %s\n", ruta_imagen, strerror(errno));
        return -1;
    }

    struct ext2_super_block_local sb;
    lseek(fd, SUPERBLOCK_OFFSET, SEEK_SET);
    read(fd, &sb, sizeof(sb));

    if (sb.s_magic != EXT2_SUPER_MAGIC) {
        fprintf(stderr, "Error: Imagen no es EXT2\n");
        close(fd);
        return -1;
    }

    if (nro_inodo <= 0 || nro_inodo > sb.s_inodes_count) {
        fprintf(stderr, "Error: número de inodo fuera de rango.\n");
        close(fd);
        return -1;
    }

    if (nro_inodo < sb.s_first_ino && nro_inodo != 2) {
        fprintf(stderr, "Error: el inodo %d está reservado y no contiene un archivo válido.\n",
                nro_inodo);
        close(fd);
        return -1;
    }

    uint32_t block_size = 1024 << sb.s_log_block_size;

    off_t offset_gd = (off_t)(sb.s_first_data_block + 1) * block_size;
    struct ext2_group_desc_local gd;
    lseek(fd, offset_gd, SEEK_SET);
    read(fd, &gd, sizeof(gd));

    uint32_t inode_size = 128;  // tamaño estándar EXT2
    off_t offset_inode = (off_t)gd.bg_inode_table * block_size;
    offset_inode += (nro_inodo - 1) * inode_size;

    struct ext2_inode_local inode;
    lseek(fd, offset_inode, SEEK_SET);
    read(fd, &inode, sizeof(inode));

    printf("== Inodo %d ==\n", nro_inodo);

    char tipo = '?';
    if      ((inode.i_mode & 0xF000) == 0x4000) tipo = 'd';
    else if ((inode.i_mode & 0xF000) == 0x8000) tipo = 'f';
    else if ((inode.i_mode & 0xF000) == 0xA000) tipo = 'l';

    printf("Tipo y permisos: ");
    printf("%c", tipo);

    char perms[10] = "rwxrwxrwx";
    
    int i;
    for (i = 0; i < 9; i++) {
        if (!(inode.i_mode & (1 << (8 - i))))
            perms[i] = '-';
    }
    printf("%s\n", perms);

    printf("UID: %u  GID: %u\n", inode.i_uid, inode.i_gid);
    printf("Tamaño: %u bytes\n", inode.i_size);
    printf("Links:  %u\n", inode.i_links_count);
    printf("Bloques (512B): %u\n", inode.i_blocks);

    char f_crea[32], f_mod[32], f_acc[32];
    epoch_convertir(inode.i_ctime, f_crea, sizeof(f_crea));
    epoch_convertir(inode.i_mtime, f_mod, sizeof(f_mod));
    epoch_convertir(inode.i_atime, f_acc, sizeof(f_acc));

    printf("Creación:     %s\n", f_crea);
    printf("Modificación: %s\n", f_mod);
    printf("Acceso:       %s\n", f_acc);

    printf("\nPunteros i_block[]:\n");

    int j;
    for (j = 0; j < 15; j++) {
        const char *tipo_ptr;
        if (j < 12) tipo_ptr = "Directo";
        else if (j == 12) tipo_ptr = "Indirecto simple";
        else if (j == 13) tipo_ptr = "Indirecto doble";
        else tipo_ptr = "Indirecto triple";

        printf("  [%2d] %-16s -> bloque %u\n", j, tipo_ptr, inode.i_block[j]);
    }

    close(fd);
    return 0;
}


int ejercicio4(const char *ruta_imagen) {
    int fd;
    struct ext2_super_block_local sb;
    struct ext2_group_desc_local gd;
    struct ext2_inode_local inode_root;
    uint32_t block_size;
    off_t off_gd;

    fd = open(ruta_imagen, O_RDONLY);
    if (fd < 0) {
        fprintf(stderr, "Error abriendo %s\n", ruta_imagen);
        return -1;
    }

    lseek(fd, SUPERBLOCK_OFFSET, SEEK_SET);
    read(fd, &sb, sizeof(sb));

    block_size = 1024 << sb.s_log_block_size;
    off_gd = (off_t)(sb.s_first_data_block + 1) * block_size;

    lseek(fd, off_gd, SEEK_SET);
    read(fd, &gd, sizeof(gd));

    if (leer_inodo(fd, &sb, &gd, 2, &inode_root) < 0) {
        fprintf(stderr, "Error leyendo inodo raíz\n");
        close(fd);
        return -1;
    }

    recorrer_bloques_directos(fd, &sb, &gd, &inode_root);

    close(fd);
    return 0;
}


int ejercicio5(const char *ruta_imagen) {
    int fd = open(ruta_imagen, O_RDONLY);
    if (fd < 0) return -1;

    struct ext2_super_block_local sb;
    lseek(fd, SUPERBLOCK_OFFSET, SEEK_SET);
    read(fd, &sb, sizeof(sb));

    uint32_t tam_bloque = 1024 << sb.s_log_block_size;

    off_t offset_gd = (off_t)(sb.s_first_data_block + 1) * tam_bloque;
    struct ext2_group_desc_local gd;
    lseek(fd, offset_gd, SEEK_SET);
    read(fd, &gd, sizeof(gd));

    unsigned char *bitmap_buf = malloc(tam_bloque);
    if (!bitmap_buf) {
        perror("malloc");
        close(fd);
        return -1;
    }

    printf("\n== Análisis de bitmaps ==\n");

    off_t offset_inode_bmp = (off_t)gd.bg_inode_bitmap * tam_bloque;
    lseek(fd, offset_inode_bmp, SEEK_SET);
    read(fd, bitmap_buf, tam_bloque);

    uint32_t inodos_ocupados_bmp = 0, inodos_libres_bmp = 0;
    contar_bits_en_mapa(bitmap_buf, sb.s_inodes_count,
                        &inodos_ocupados_bmp, &inodos_libres_bmp);

    printf("Inodos ocupados (bitmap): %u\n", inodos_ocupados_bmp);
    printf("Inodos libres (bitmap):   %u\n", inodos_libres_bmp);

    off_t offset_block_bmp = (off_t)gd.bg_block_bitmap * tam_bloque;
    lseek(fd, offset_block_bmp, SEEK_SET);
    read(fd, bitmap_buf, tam_bloque);

    uint32_t bloques_ocupados_bmp = 0, bloques_libres_bmp = 0;
    contar_bits_en_mapa(bitmap_buf, sb.s_blocks_count,
                        &bloques_ocupados_bmp, &bloques_libres_bmp);

    printf("Bloques ocupados (bitmap): %u\n", bloques_ocupados_bmp);
    printf("Bloques libres (bitmap):   %u\n", bloques_libres_bmp);

    printf("\nComparación con superbloque:\n");
    printf("Inodos libres (sb) vs bitmap:   %u vs %u\n",
           sb.s_free_inodes_count, inodos_libres_bmp);

    printf("Bloques libres (sb) vs bitmap:  %u vs %u\n",
           sb.s_free_blocks_count, bloques_libres_bmp);

    if (sb.s_free_inodes_count == inodos_libres_bmp &&
        sb.s_free_blocks_count == bloques_libres_bmp) {
        printf("FS consistente según contadores de superbloque y bitmaps.\n");
    } else {
        printf("FS inconsistente según contadores de superbloque y bitmaps.\n");
    }

    free(bitmap_buf);
    close(fd);
    return 0;
}


int main(int argc, char *argv[]) {

    imprimir_info_grupo();

    if (argc < 3) {
        mostrar_uso(argv[0]);
        return 1;
    }

    const char *opcion = argv[1];
    const char *ruta_imagen = argv[argc - 1];

    if (strcmp(opcion, "-s") == 0) {
        if (argc != 3) { mostrar_uso(argv[0]); return 1; }
        return ejercicio1(ruta_imagen);
    }
    else if (strcmp(opcion, "-g") == 0) {
        if (argc != 3) { mostrar_uso(argv[0]); return 1; }
        return ejercicio2(ruta_imagen);
    }
    else if (strcmp(opcion, "-i") == 0) {
        if (argc != 4) { mostrar_uso(argv[0]); return 1; }
        return ejercicio3(ruta_imagen, atoi(argv[2]));
    }
    else if (strcmp(opcion, "-r") == 0) {
        if (argc != 3) { mostrar_uso(argv[0]); return 1; }
        return ejercicio4(ruta_imagen);
    }
    else if (strcmp(opcion, "-b") == 0) {
        if (argc != 3) { mostrar_uso(argv[0]); return 1; }
        return ejercicio5(ruta_imagen);
    }
    else {
        mostrar_uso(argv[0]);
        return 1;
    }
}
