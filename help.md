# Prepare WSL Ubuntu

```
sudo apt update
sudo apt install -y build-essential mingw-w64 wget unzip
```

# check the cross compiler exists

```
x86_64-w64-mingw32-g++ --version
```

# Create a folder as below and place all files within it

```
mkdir sqlite-npp
```
# Compile the file

```
cd sqlite-npp
chmod +x build.sh
./build.sh
```

# When placing the dll file in Notepad++ make sure you place it inside a folder having a same name as the dll

# If you need extra gui

add files Gui.inc & patch.sh additionally(you can ignore these files if you don't need a advanced ui)
```
cd sqlite-npp
./patch.sh
./build.sh
```
