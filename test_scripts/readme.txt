Para ejecutar scripts:
-Abrir terminal en esta carpeta.
-Darle permisos al script:
       chmod +x nombre_del_script.sh
-Correr el script:
        ./nombre_del_script.sh
Si algún script queda tildado, cerrar la consola y tirar:
   pkill master 2>/dev/null
   pkill worker 2>/dev/null
   pkill storage 2>/dev/null


flags:
-Limpiar logs: –clean-logs
-No limpiar logs: –no-clean-logs ó no pasar flag